#include "msr.h"
#include "log.h"
#include "util.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cpuid.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace epz {

namespace {

// Presets MSR AMD (memes valeurs que XMRig) :
// 0xC0011020 : configuration charge/store ; 0xC0011021 : cache d'instructions
// (bit 5 preserve par masque) ; 0xC0011022 : cache de donnees ; 0xC001102B : controle coeur.
const MsrTuner::Entry kZen12[] = { // ryzen_17h (Zen / Zen+ / Zen 2, famille 0x17)
    {0xC0011020u, 0x0000000000000000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC0011021u, 0x0000000000000040ULL, 0xFFFFFFFFFFFFFFDFULL},
    {0xC0011022u, 0x0000000001510000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC001102Bu, 0x000000002000CC16ULL, 0xFFFFFFFFFFFFFFFFULL},
};

const MsrTuner::Entry kZen3[] = { // ryzen_19h (Zen 3, famille 0x19 hors Zen 4)
    {0xC0011020u, 0x0004480000000000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC0011021u, 0x001C000200000040ULL, 0xFFFFFFFFFFFFFFDFULL},
    {0xC0011022u, 0xC000000401570000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC001102Bu, 0x000000002000CC10ULL, 0xFFFFFFFFFFFFFFFFULL},
};

const MsrTuner::Entry kZen4[] = { // ryzen_19h_zen4 (Zen 4) et ryzen_1Ah_zen5 (Zen 5)
    {0xC0011020u, 0x0004400000000000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC0011021u, 0x0004000000000040ULL, 0xFFFFFFFFFFFFFFDFULL},
    {0xC0011022u, 0x8680000401570000ULL, 0xFFFFFFFFFFFFFFFFULL},
    {0xC001102Bu, 0x000000002040CC10ULL, 0xFFFFFFFFFFFFFFFFULL},
};

struct Preset {
    const char *name = "aucun";
    const MsrTuner::Entry *entries = nullptr;
    size_t count = 0;
};

// Renvoie le preset adapte au CPU (CPUID), ou name="aucun" si non concerne.
Preset detect_preset()
{
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    Preset none;
    if (!__get_cpuid(0, &eax, &ebx, &ecx, &edx)) return none;
    char vendor[13];
    std::memcpy(vendor + 0, &ebx, 4);
    std::memcpy(vendor + 4, &edx, 4);
    std::memcpy(vendor + 8, &ecx, 4);
    vendor[12] = '\0';
    if (std::strcmp(vendor, "AuthenticAMD") != 0) return none;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return none;

    const unsigned int base_family = (eax >> 8) & 0xF;
    const unsigned int ext_family = (eax >> 20) & 0xFF;
    const unsigned int family = base_family == 0xF ? base_family + ext_family : base_family;
    const unsigned int model = ((eax >> 16) & 0xF) << 4 | ((eax >> 4) & 0xF);

    Preset p;
    p.name = "aucun";
    if (family == 0x17) {
        p.name = "zen1-2 (ryzen_17h)";
        p.entries = kZen12;
        p.count = sizeof(kZen12) / sizeof(kZen12[0]);
    } else if (family == 0x19) {
        if (model == 0x61 || model == 0x75) {
            p.name = "zen4 (ryzen_19h_zen4)";
            p.entries = kZen4;
            p.count = sizeof(kZen4) / sizeof(kZen4[0]);
        } else {
            p.name = "zen3 (ryzen_19h)";
            p.entries = kZen3;
            p.count = sizeof(kZen3) / sizeof(kZen3[0]);
        }
    } else if (family == 0x1A) {
        p.name = "zen5 (ryzen_1Ah_zen5)";
        p.entries = kZen4;
        p.count = sizeof(kZen4) / sizeof(kZen4[0]);
    }
    return p;
}

#ifndef _WIN32
bool msr_read(int fd, uint32_t reg, uint64_t &value)
{
    return ::pread(fd, &value, sizeof(value), static_cast<off_t>(reg)) == static_cast<ssize_t>(sizeof(value));
}

bool msr_write(int fd, uint32_t reg, uint64_t value)
{
    return ::pwrite(fd, &value, sizeof(value), static_cast<off_t>(reg)) == static_cast<ssize_t>(sizeof(value));
}
#endif

} // namespace

bool MsrTuner::apply(std::string &message)
{
    saved_.clear();
    changed_ = 0;
    cpus_total_ = 0;
    applied_ = false;
    preset_name_ = "aucun";
    cpu_desc_.clear();

    // Description CPU pour le journal et l'API.
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    unsigned int family = 0, model = 0;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        const unsigned int base_family = (eax >> 8) & 0xF;
        const unsigned int ext_family = (eax >> 20) & 0xFF;
        family = base_family == 0xF ? base_family + ext_family : base_family;
        model = ((eax >> 16) & 0xF) << 4 | ((eax >> 4) & 0xF);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "famille 0x%02X modele 0x%02X", family, model);
        cpu_desc_ = buf;
    }

    const Preset preset = detect_preset();
    if (preset.count == 0) {
        preset_name_ = "aucun";
        message = "CPU non concerne (preset MSR : AMD Ryzen Zen 1/2/3/4/5 uniquement";
        if (!cpu_desc_.empty()) message += ", " + cpu_desc_;
        message += ")";
        return false;
    }
    preset_name_ = preset.name;

#ifdef _WIN32
    // Windows n'expose pas /dev/cpu/N/msr : le prereglage demanderait un pilote
    // noyau (WinRing0 & co). Le minage continue normalement sans.
    message = "prereglement MSR non disponible sous Windows (pilote noyau requis ; sans effet sur le minage)";
    return false;
#else
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    const int cpus = n > 0 ? static_cast<int>(n) : 1;
    int opened = 0;
    int errors = 0;

    for (int cpu = 0; cpu < cpus; ++cpu) {
        char path[64];
        std::snprintf(path, sizeof(path), "/dev/cpu/%d/msr", cpu);
        const int fd = ::open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            if (cpu == 0) {
                message = std::string("acces a ") + path + " impossible : " + std::strerror(errno) +
                          " (privileges root et module msr requis)";
                saved_.clear();
                return false;
            }
            ++errors;
            continue;
        }
        ++opened;
        for (size_t i = 0; i < preset.count; ++i) {
            const auto &e = preset.entries[i];
            uint64_t old = 0;
            if (!msr_read(fd, e.reg, old)) {
                ++errors;
                continue;
            }
            saved_.push_back(Saved{cpu, e.reg, old});
            const uint64_t v = (old & ~e.mask) | (e.value & e.mask);
            if (v != old) {
                if (!msr_write(fd, e.reg, v)) {
                    ++errors;
                    continue;
                }
                ++changed_;
            }
        }
        ::close(fd);
    }

    if (opened == 0) {
        saved_.clear();
        message = "aucun CPU accessible via /dev/cpu/N/msr";
        return false;
    }
    cpus_total_ = opened;
    applied_ = true;
    char buf[320];
    if (changed_ > 0) {
        std::snprintf(buf, sizeof(buf), "preset MSR AMD %s applique (%s) : %d registre(s) modifies sur %d CPU logiques (%d erreur(s))",
                      preset.name, cpu_desc_.c_str(), changed_, opened, errors);
    } else {
        std::snprintf(buf, sizeof(buf), "preset MSR AMD %s deja en place (%s) sur %d CPU logiques",
                      preset.name, cpu_desc_.c_str(), opened);
    }
    message = buf;
    return true;
#endif
}

void MsrTuner::restore()
{
    if (saved_.empty()) return;
#ifndef _WIN32
    int restored = 0;
    for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) {
        char path[64];
        std::snprintf(path, sizeof(path), "/dev/cpu/%d/msr", it->cpu);
        const int fd = ::open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        if (msr_write(fd, it->reg, it->old_value)) ++restored;
        ::close(fd);
    }
    saved_.clear();
    LOG_I("msr", "valeurs MSR d'origine restaurees (%d registres)", restored);
#endif
}

} // namespace epz
