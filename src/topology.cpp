#include "topology.h"
#include "log.h"
#include "platform.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <vector>

#ifndef _WIN32

#include <dirent.h>
#include <sched.h>
#include <unistd.h>

namespace epz {

namespace {

std::string read_trim(const std::string &path)
{
    std::ifstream in(path);
    std::string s;
    if (!in) return std::string();
    std::getline(in, s);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
    return s.substr(b);
}

long long parse_int(const std::string &s)
{
    if (s.empty()) return -1;
    char *end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    return (end && *end == '\0') ? v : -1;
}

long long parse_size(const std::string &s)
{
    if (s.empty()) return -1;
    char *end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (!end || end == s.c_str()) return -1;
    while (*end == ' ') ++end;
    const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(*end)));
    if (u == 'K') v *= 1024LL;
    else if (u == 'M') v *= 1024LL * 1024LL;
    else if (u == 'G') v *= 1024LL * 1024LL * 1024LL;
    return v;
}

struct CacheInfo {
    long long l3_bytes = -1;
    std::string key;
};

CacheInfo cache_for_cpu(int cpu)
{
    CacheInfo info;
    char dirbuf[128];
    std::snprintf(dirbuf, sizeof(dirbuf), "/sys/devices/system/cpu/cpu%d/cache", cpu);
    DIR *dir = ::opendir(dirbuf);
    if (!dir) return info;
    while (dirent *e = ::readdir(dir)) {
        if (e->d_name[0] != 'i' || e->d_name[1] != 'n' || e->d_name[2] != 'd' || e->d_name[3] != 'e' || e->d_name[4] != 'x') continue;
        const std::string base = std::string(dirbuf) + "/" + e->d_name;
        if (parse_int(read_trim(base + "/level")) != 3) continue;
        info.l3_bytes = parse_size(read_trim(base + "/size"));
        info.key = read_trim(base + "/shared_cpu_list");
        if (info.key.empty()) info.key = std::string("cpu") + std::to_string(cpu);
        break;
    }
    ::closedir(dir);
    return info;
}

struct Core {
    int id = 0;
    std::vector<int> siblings; // CPU logiques autorises, tries
};

struct Domain {
    std::string key;
    long long l3_bytes = -1;
    std::map<std::pair<int, int>, Core> cores; // (package, core_id) -> coeurs
    std::set<int> cpus;
};

} // namespace

ThreadPlan plan_threads(int requested, bool force, int hint_percent)
{
    ThreadPlan plan;

    std::vector<int> allowed = allowed_cpus();
    if (allowed.empty()) allowed.push_back(0);
    plan.logical = static_cast<int>(allowed.size());

    // Regroupement par domaine de cache L3 (comme XMRig : 2 Mo de L3 par thread).
    std::map<std::string, Domain> domains;
    for (int cpu : allowed) {
        char path[128];
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/topology", cpu);
        const std::string topo = path;
        const long long pkg = parse_int(read_trim(topo + "/physical_package_id"));
        const long long core = parse_int(read_trim(topo + "/core_id"));
        const CacheInfo ci = cache_for_cpu(cpu);
        Domain &d = domains[ci.key.empty() ? ("cpu" + std::to_string(cpu)) : ci.key];
        d.key = ci.key;
        if (d.l3_bytes < 0) d.l3_bytes = ci.l3_bytes;
        d.cpus.insert(cpu);
        if (pkg >= 0 && core >= 0) {
            Core &c = d.cores[{static_cast<int>(pkg), static_cast<int>(core)}];
            c.id = static_cast<int>(core);
            c.siblings.push_back(cpu);
        } else {
            // Pas d'information topologique : chaque CPU logique est traite comme un coeur.
            Core &c = d.cores[{0, cpu}];
            c.id = cpu;
            c.siblings.push_back(cpu);
        }
    }

    bool have_sysfs = false;
    for (const auto &kv : domains) {
        if (!kv.second.cores.empty()) {
            have_sysfs = true;
            break;
        }
    }

    if (!have_sysfs) {
        // Repli : tous les CPU logiques autorises, dans l'ordre.
        plan.source = "defaut";
        plan.recommended = plan.logical;
        plan.physical = plan.logical;
        plan.cpus = allowed;
    } else {
        plan.source = "sysfs";
        std::vector<int> primary, extra;
        int physical = 0;

        // Domaine avec le plus petit CPU en premier (ordre stable).
        std::vector<const Domain *> ordered;
        for (const auto &kv : domains) ordered.push_back(&kv.second);
        std::sort(ordered.begin(), ordered.end(), [](const Domain *a, const Domain *b) {
            return *a->cpus.begin() < *b->cpus.begin();
        });

        for (const Domain *d : ordered) {
            if (d->cores.empty()) continue;
            // Coeurs tries par plus petit CPU logique (evite de melanger les CCD).
            std::vector<const Core *> cores;
            for (const auto &kv : d->cores) cores.push_back(&kv.second);
            std::sort(cores.begin(), cores.end(), [](const Core *a, const Core *b) {
                return a->siblings.front() < b->siblings.front();
            });
            physical += static_cast<int>(cores.size());

            // Capacite du domaine : 2 Mo de cache L3 par thread (formule XMRig :
            // (L3 + 1 Mo) / 2 Mo), plafonnee par les CPU logiques du domaine.
            const int domain_logical = static_cast<int>(d->cpus.size());
            int capacity = domain_logical;
            if (d->l3_bytes > 0) {
                const long long k = (d->l3_bytes + (1LL << 20)) / (2LL << 20);
                capacity = static_cast<int>(std::max<long long>(1, std::min<long long>(k, domain_logical)));
            }
            // Remplit niveau par niveau : d'abord un thread par coeur physique,
            // puis les freres SMT si la capacite L3 le permet.
            int added = 0;
            for (size_t level = 0; added < capacity; ++level) {
                bool any = false;
                for (const Core *c : cores) {
                    if (c->siblings.size() <= level) continue;
                    any = true;
                    if (added < capacity) {
                        primary.push_back(c->siblings[level]);
                        ++added;
                    }
                }
                if (!any) break;
            }
            // Le reste (SMT au-dela de la capacite L3) pour --threads-force.
            std::set<int> taken(primary.begin(), primary.end());
            for (size_t level = 0; level < 16; ++level) {
                bool any = false;
                for (const Core *c : cores) {
                    if (c->siblings.size() <= level) continue;
                    any = true;
                    const int cpu = c->siblings[level];
                    if (!taken.count(cpu)) extra.push_back(cpu);
                }
                if (!any) break;
            }
        }

        plan.physical = std::max(1, physical);
        plan.cpus = primary;
        plan.cpus.insert(plan.cpus.end(), extra.begin(), extra.end());
        plan.recommended = static_cast<int>(primary.size());
        if (plan.recommended < 1) {
            plan.recommended = plan.logical;
            plan.cpus = allowed;
        }
    }

    plan.recommended = std::max(1, std::min(plan.recommended, plan.logical));

    int effective = plan.recommended;
    if (requested <= 0) {
        if (hint_percent > 0) {
            effective = std::max(1, plan.recommended * std::min(100, hint_percent) / 100);
        }
    } else {
        effective = std::min(requested, plan.logical);
        if (!force) effective = std::min(effective, plan.recommended);
    }
    plan.effective = std::max(1, std::min(effective, plan.logical));

    // S'assure que cpus couvre au moins les CPU logiques autorises.
    if (static_cast<int>(plan.cpus.size()) < plan.logical) {
        std::set<int> have(plan.cpus.begin(), plan.cpus.end());
        for (int cpu : allowed) {
            if (!have.count(cpu)) plan.cpus.push_back(cpu);
        }
    }
    return plan;
}

} // namespace epz

#else // _WIN32

namespace epz {

namespace {

template <typename Fn>
bool enum_lpi(LOGICAL_PROCESSOR_RELATIONSHIP rel, Fn fn)
{
    DWORD len = 0;
    ::GetLogicalProcessorInformationEx(rel, nullptr, &len);
    if (len == 0) return false;
    std::vector<unsigned char> buf(len);
    if (!::GetLogicalProcessorInformationEx(rel, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
        return false;
    }
    size_t off = 0;
    while (off < len) {
        auto *info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        if (info->Size == 0) break;
        fn(info);
        off += info->Size;
    }
    return true;
}

} // namespace

ThreadPlan plan_threads(int requested, bool force, int hint_percent)
{
    ThreadPlan plan;
    const std::vector<int> allowed = allowed_cpus();
    const std::set<int> allowed_set(allowed.begin(), allowed.end());
    plan.logical = std::max(1, static_cast<int>(allowed.size()));

    // Coeurs physiques et processeurs logiques freres (Windows 7+).
    std::vector<std::vector<int>> cores;
    enum_lpi(RelationProcessorCore, [&](PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX info) {
        if (info->Relationship != RelationProcessorCore) return;
        const GROUP_AFFINITY ga = info->Processor.GroupMask[0];
        if (ga.Group != 0) return;
        std::vector<int> sibs;
        for (int b = 0; b < 64; ++b) {
            if (ga.Mask & (static_cast<KAFFINITY>(1) << b)) {
                if (allowed_set.count(b)) sibs.push_back(b);
            }
        }
        if (!sibs.empty()) cores.push_back(sibs);
    });

    // Cache L3 total (par domaine CCD/CCX sur AMD, par socket sur Intel).
    long long l3_bytes = -1;
    enum_lpi(RelationCache, [&](PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX info) {
        if (info->Relationship != RelationCache) return;
        if (info->Cache.Level == 3 && info->Cache.CacheSize > 0) {
            if (l3_bytes < 0) l3_bytes = 0;
            l3_bytes += static_cast<long long>(info->Cache.CacheSize);
        }
    });

    if (cores.empty()) {
        plan.source = "defaut";
        plan.physical = plan.logical;
        plan.recommended = plan.logical;
        plan.cpus = allowed;
    } else {
        plan.source = "win32";
        plan.physical = static_cast<int>(cores.size());
        // Meme formule que sous Linux : (L3 + 1 Mo) / 2 Mo par thread, plafonne
        // par le nombre de CPU logiques. Sans info L3 : un thread par coeur physique.
        int capacity = plan.physical;
        if (l3_bytes > 0) {
            const long long k = (l3_bytes + (1LL << 20)) / (2LL << 20);
            capacity = static_cast<int>(std::max<long long>(1, std::min<long long>(k, plan.logical)));
        }
        std::sort(cores.begin(), cores.end(), [](const std::vector<int> &a, const std::vector<int> &b) {
            return a.front() < b.front();
        });
        std::vector<int> primary, extra;
        for (size_t level = 0; static_cast<int>(primary.size()) < capacity; ++level) {
            bool any = false;
            for (const auto &c : cores) {
                if (c.size() <= level) continue;
                any = true;
                if (static_cast<int>(primary.size()) < capacity) primary.push_back(c[level]);
            }
            if (!any) break;
        }
        std::set<int> taken(primary.begin(), primary.end());
        for (size_t level = 0; level < 16; ++level) {
            bool any = false;
            for (const auto &c : cores) {
                if (c.size() <= level) continue;
                any = true;
                if (!taken.count(c[level])) extra.push_back(c[level]);
            }
            if (!any) break;
        }
        plan.cpus = primary;
        plan.cpus.insert(plan.cpus.end(), extra.begin(), extra.end());
        plan.recommended = static_cast<int>(primary.size());
        if (plan.recommended < 1) {
            plan.recommended = plan.logical;
            plan.cpus = allowed;
        }
    }

    plan.recommended = std::max(1, std::min(plan.recommended, plan.logical));

    int effective = plan.recommended;
    if (requested <= 0) {
        if (hint_percent > 0) {
            effective = std::max(1, plan.recommended * std::min(100, hint_percent) / 100);
        }
    } else {
        effective = std::min(requested, plan.logical);
        if (!force) effective = std::min(effective, plan.recommended);
    }
    plan.effective = std::max(1, std::min(effective, plan.logical));

    if (static_cast<int>(plan.cpus.size()) < plan.logical) {
        std::set<int> have(plan.cpus.begin(), plan.cpus.end());
        for (int cpu : allowed) {
            if (!have.count(cpu)) plan.cpus.push_back(cpu);
        }
    }
    return plan;
}

} // namespace epz

#endif
