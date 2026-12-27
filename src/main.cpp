#include "api.h"
#include "cli.h"
#include "core.h"
#include "log.h"
#include "msr.h"
#include "rx.h"
#include "stratum.h"
#include "util.h"
#include "version.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace epz {

namespace {

volatile sig_atomic_t g_stop = 0;

void on_signal(int)
{
    g_stop = 1;
}

std::string exe_dir()
{
    char buf[4096] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    std::string path(buf, static_cast<size_t>(n));
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

std::string resolve_lib_dir(const Options &opt, const std::string &def)
{
    if (!opt.lib_dir.empty()) return opt.lib_dir;
    const char *env = std::getenv("EPZMINER_LIB_DIR");
    if (env && *env) return env;
    return def;
}

void log_speed(HashrateMeter &meter)
{
    double r10 = 0.0, r60 = 0.0, r900 = 0.0, max10 = 0.0;
    u64 total = 0;
    meter.get(r10, r60, r900, max10, total);
    const double top = std::max(std::max(r10, r60), std::max(r900, max10));
    char a[32], b[32], c[32], m[32];
    const char *unit = "H/s";
    if (top >= 1e6) {
        unit = "MH/s";
        std::snprintf(a, sizeof(a), "%.2f", r10 / 1e6);
        std::snprintf(b, sizeof(b), "%.2f", r60 / 1e6);
        std::snprintf(c, sizeof(c), "%.2f", r900 / 1e6);
        std::snprintf(m, sizeof(m), "%.2f", max10 / 1e6);
    } else if (top >= 1000.0) {
        unit = "kH/s";
        std::snprintf(a, sizeof(a), "%.2f", r10 / 1e3);
        std::snprintf(b, sizeof(b), "%.2f", r60 / 1e3);
        std::snprintf(c, sizeof(c), "%.2f", r900 / 1e3);
        std::snprintf(m, sizeof(m), "%.2f", max10 / 1e3);
    } else {
        std::snprintf(a, sizeof(a), "%.1f", r10);
        std::snprintf(b, sizeof(b), "%.1f", r60);
        std::snprintf(c, sizeof(c), "%.1f", r900);
        std::snprintf(m, sizeof(m), "%.1f", max10);
    }
    LOG_I("miner", "speed 10s/60s/15m %s %s %s %s max %s %s", a, b, c, unit, m, unit);
}

void print_config(const Options &opt, const std::string &lib_dir)
{
    LOG_I("about", "EPZminer %s - mineur CPU original (Epic Cash rx/epic + Zecnero rx/zecnero2)", EPZMINER_VERSION);
    LOG_I("about", "RandomX officiel : v1.2.1 (rx/epic) et v2 + sel Zecnero (rx/zecnero2), BSD-3 ; frais de developpement : %d %% du temps de minage", opt.donate_level);
    LOG_I("frais", "frais de developpement : %d %% (fenetre de %llu s, minimum %d %%, maximum %d %%) ; portefeuilles du projet sur le pool de chaque piece",
          opt.donate_level, static_cast<unsigned long long>(kDonateWindowMs / 1000), kDonateMinLevel, kDonateMaxLevel);
    int n = 0;
    const bool dual = opt.pools.size() > 1;
    for (const auto &p : opt.pools) {
        ++n;
        LOG_I("net", "POOL #%d %s %s://%s:%d algo %s (%s)", n, source_name(p.source),
              p.tls ? "stratum+ssl" : "stratum+tcp", p.host.c_str(), p.port, algo_name(p.algo),
              (p.source == Source::Epic || !dual) ? "principal" : "repli");
    }
    if (opt.pools.empty()) LOG_W("net", "aucun pool configure");
    const std::string init = opt.init_threads > 0 ? std::to_string(opt.init_threads) : std::string("auto");
    LOG_I("cpu", "%d threads%s, affinite %s, hugepages %s, initialisation dataset %s", opt.threads,
          opt.threads_recommended > 0 ? (" (recommande " + std::to_string(opt.threads_recommended) + " pour " +
                                         std::to_string(opt.cores_physical) + " coeurs / " +
                                         std::to_string(opt.cpus_logical) + " CPU logiques)").c_str() : "",
          opt.affinity ? "oui" : "non", opt.huge_pages ? "activees" : "desactivees", init.c_str());
    if (opt.threads_requested > 0 && opt.threads < opt.threads_requested) {
        LOG_W("cpu", "threads : %d demandes -> %d retenus (recommandation cache L3 comme XMRig ; --threads-force pour outrepasser)",
              opt.threads_requested, opt.threads);
    }
    if (opt.http_enabled) LOG_I("api", "HTTP API locale : http://127.0.0.1:%d/1/summary", opt.http_port);
    else LOG_I("api", "API HTTP locale desactivee (--api-port N pour l'activer)");
    LOG_I("about", "bibliotheques RandomX : %s", lib_dir.c_str());
}

int run_benchmark(const Options &opt, const std::string &lib_dir)
{
    const std::string label = opt.bench_rxepic ? "rx/epic" : "rx/zecnero2";
    const std::string lib_path = lib_dir + (opt.bench_rxepic ? "/libepzminer_rxepic.so" : "/libepzminer_rxzmr.so");
    RxApi api;
    std::string err;
    if (!api.load(lib_path, err)) {
        std::printf("benchmark : %s\n", err.c_str());
        return 1;
    }
    const randomx_flags base = api.get_flags();
    std::printf("EPZminer benchmark %s : bibliotheque %s\n", label.c_str(), lib_path.c_str());

    MsrTuner bench_msr;
    std::string bench_msr_msg;
    if (opt.msr && bench_msr.apply(bench_msr_msg)) std::printf("  MSR : %s\n", bench_msr_msg.c_str());
    else if (opt.msr) std::printf("  MSR : non applique (%s)\n", bench_msr_msg.c_str());

    randomx_cache *cache = nullptr;
    bool cache_huge = false;
    if (opt.huge_pages) {
        cache = api.alloc_cache(static_cast<randomx_flags>(base | RX_FLAG_LARGE_PAGES));
        cache_huge = cache != nullptr;
    }
    if (!cache) cache = api.alloc_cache(base);
    if (!cache) {
        std::printf("benchmark : allocation du cache RandomX impossible\n");
        api.unload();
        return 1;
    }
    randomx_dataset *dataset = nullptr;
    bool dataset_huge = false;
    if (opt.huge_pages) {
        dataset = api.alloc_dataset(static_cast<randomx_flags>(base | RX_FLAG_LARGE_PAGES));
        dataset_huge = dataset != nullptr;
    }
    if (!dataset) dataset = api.alloc_dataset(base);
    const randomx_flags vm_flags = static_cast<randomx_flags>(base | (dataset ? RX_FLAG_FULL_MEM : 0) |
                                                              (opt.bench_rxepic ? 0 : RX_FLAG_V2));
    std::printf("  cache 256 Mo (hugepages: %s), dataset %s (hugepages: %s), JIT: %s, AES: %s\n",
                cache_huge ? "oui" : "non", dataset ? "2,1 Go" : "absent (mode lent)",
                dataset ? (dataset_huge ? "oui" : "non") : "-", (base & RX_FLAG_JIT) ? "oui" : "non",
                (base & RX_FLAG_HARD_AES) ? "materiel" : "logiciel");

    u8 seed[32] = {};
    api.init_cache(cache, seed, sizeof(seed));
    const int hw = std::max(1, static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN)));
    const int init_threads = opt.init_threads > 0 ? opt.init_threads : hw;
    const u64 ti = steady_ms();
    if (dataset) rx_init_dataset_parallel(api, dataset, cache, init_threads);
    std::printf("  initialisation %s en %llu ms (%d threads)\n", dataset ? "dataset" : "cache (mode lent)",
                static_cast<unsigned long long>(steady_ms() - ti), dataset ? init_threads : 1);

    const int threads = opt.bench_threads > 0 ? opt.bench_threads : opt.threads;
    const int seconds = opt.bench_seconds > 0 ? opt.bench_seconds : 10;
    // Affinite CPU des threads de benchmark (meme logique que les threads de minage).
    std::vector<int> cpus;
    if (opt.affinity) {
        if (!opt.cpus.empty()) {
            cpus = opt.cpus; // ordre topologique (coeurs physiques d'abord)
        } else {
            cpu_set_t set;
            CPU_ZERO(&set);
            if (sched_getaffinity(0, sizeof(set), &set) == 0) {
                for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
                    if (CPU_ISSET(cpu, &set)) cpus.push_back(cpu);
                }
            }
        }
    }
    std::atomic<u64> hashes{0};
    std::atomic<bool> run{true};
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(threads));
    for (int t = 0; t < threads; ++t) {
        pool.emplace_back([&api, vm_flags, cache, dataset, &hashes, &run, &cpus, t] {
            if (!cpus.empty()) {
                cpu_set_t one;
                CPU_ZERO(&one);
                CPU_SET(cpus[static_cast<size_t>(t) % cpus.size()], &one);
                pthread_setaffinity_np(pthread_self(), sizeof(one), &one);
            }
            randomx_vm *vm = api.create_vm(vm_flags, cache, dataset);
            if (!vm) return;
            std::array<u8, 96> a{}, b{};
            for (size_t i = 0; i < a.size(); ++i) a[i] = static_cast<u8>((i * 37 + t * 11 + 3) & 0xFF);
            b = a;
            u32 n = static_cast<u32>(t) * 0x9E3779B9u + 1u;
            api.hash_first(vm, a.data(), a.size());
            u8 hash[32];
            while (run.load(std::memory_order_relaxed)) {
                ++n;
                b[0] = static_cast<u8>(n);
                b[1] = static_cast<u8>(n >> 8);
                b[2] = static_cast<u8>(n >> 16);
                b[3] = static_cast<u8>(n >> 24);
                api.hash_next(vm, b.data(), b.size(), hash);
                hashes.fetch_add(1, std::memory_order_relaxed);
                a.swap(b);
            }
            api.destroy_vm(vm);
        });
    }
    const u64 tb = steady_ms();
    for (int i = 0; i < seconds; ++i) std::this_thread::sleep_for(std::chrono::seconds(1));
    run = false;
    for (auto &th : pool) th.join();
    const double elapsed = static_cast<double>(steady_ms() - tb) / 1000.0;
    const double rate = elapsed > 0.0 ? static_cast<double>(hashes.load()) / elapsed : 0.0;
    char rbuf[64];
    if (rate >= 1000.0) std::snprintf(rbuf, sizeof(rbuf), "%.2f kH/s", rate / 1000.0);
    else std::snprintf(rbuf, sizeof(rbuf), "%.1f H/s", rate);
    std::printf("  benchmark %s : %d threads, %.1f s, %llu hashes -> %s (%.0f H/s)\n", label.c_str(), threads,
                elapsed, static_cast<unsigned long long>(hashes.load()), rbuf, rate);

    if (bench_msr.active()) bench_msr.restore();
    if (dataset) api.release_dataset(dataset);
    api.release_cache(cache);
    api.unload();
    return rate > 0.0 ? 0 : 1;
}

} // namespace

} // namespace epz

int main(int argc, char **argv)
{
    using namespace epz;

    bool color = isatty(STDOUT_FILENO) != 0;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && std::strcmp(argv[i], "--no-color") == 0) color = false;
    }
    Logger::get().init(color, "");

    Options opt;
    std::string err;
    if (!parse_options(argc, argv, opt, err)) {
        std::fprintf(stderr, "epzminer : %s\nVoir 'epzminer --help'.\n", err.c_str());
        return 1;
    }
    if (opt.help) {
        std::fputs(usage_text().c_str(), stdout);
        return 0;
    }
    if (opt.version) {
        std::printf("epzminer %s (moteurs RandomX officiels : rx/epic v1.2.1, rx/zecnero2 v2 + sel Zecnero)\n", EPZMINER_VERSION);
        return 0;
    }

    if (opt.no_color) color = false;
    Logger::get().init(color, opt.log_file);
    Logger::get().set_debug(opt.debug);

    const std::string lib_dir = resolve_lib_dir(opt, exe_dir());

    if (opt.self_test) {
        LOG_I("about", "EPZminer %s : auto-test (bibliotheques : %s)", EPZMINER_VERSION, lib_dir.c_str());
        const int rx_rc = run_self_test(lib_dir);
        const int proto_rc = run_protocol_tests();
        Logger::get().shutdown();
        return (rx_rc == 0 && proto_rc == 0) ? 0 : 1;
    }
    if (opt.benchmark) {
        const int rc = run_benchmark(opt, lib_dir);
        Logger::get().shutdown();
        return rc;
    }

    print_config(opt, lib_dir);

    if (opt.dry_run) {
        bool ok = true;
        for (const auto &p : opt.pools) {
            const std::string lib = lib_dir + (p.source == Source::Epic ? "/libepzminer_rxepic.so" : "/libepzminer_rxzmr.so");
            RxApi api;
            std::string lerr;
            if (!api.load(lib, lerr)) {
                LOG_E("dry-run", "%s", lerr.c_str());
                ok = false;
            } else {
                api.unload();
            }
        }
        LOG_I("dry-run", "%s", ok ? "configuration valide : aucun pool contacte, aucun minage lance."
                                  : "bibliotheques RandomX manquantes ou invalides.");
        Logger::get().shutdown();
        return ok ? 0 : 1;
    }

    struct sigaction sa{};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr); // certains lanceurs (screen/mmpOS) arretent le mineur par SIGHUP
    std::signal(SIGPIPE, SIG_IGN);

    // Prereglage des registres MSR (AMD Zen 4/5) : sans effet sur les autres CPU,
    // necessite root et /dev/cpu/N/msr ; un echec n'empeche pas le minage.
    MsrTuner msr;
    if (opt.msr) {
        std::string msr_msg;
        if (msr.apply(msr_msg)) LOG_I("msr", "%s", msr_msg.c_str());
        else LOG_W("msr", "non applique : %s", msr_msg.c_str());
    } else {
        LOG_I("msr", "prereglage MSR desactive (--randomx-wrmsr=0)");
    }

    bool have_epic = false, have_zmr = false;
    for (const auto &p : opt.pools) {
        if (p.source == Source::Epic) have_epic = true;
        if (p.source == Source::Zmr) have_zmr = true;
    }

    const int hw = std::max(1, static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN)));
    const int init_threads = opt.init_threads > 0 ? opt.init_threads
                            : (have_epic && have_zmr ? std::max(1, hw / 2) : hw);

    std::unique_ptr<RxVariant> rxepic, rxzmr;
    if (have_epic) {
        rxepic.reset(new RxVariant("rx/epic", lib_dir + "/libepzminer_rxepic.so", init_threads, opt.huge_pages));
        std::string e;
        if (!rxepic->load(e) || !rxepic->alloc_memory(e)) {
            LOG_E("randomx", "%s", e.c_str());
            return 1;
        }
        rxepic->start();
    }
    if (have_zmr) {
        rxzmr.reset(new RxVariant("rx/zecnero2", lib_dir + "/libepzminer_rxzmr.so", init_threads, opt.huge_pages, true));
        std::string e;
        if (!rxzmr->load(e) || !rxzmr->alloc_memory(e)) {
            LOG_E("randomx", "%s", e.c_str());
            return 1;
        }
        rxzmr->start();
    }

    HashrateMeter meter;
    Stats stats;
    Stats dev_stats("frais"); // statistiques des partages de frais, separees de celles de l'utilisateur
    Coordinator coord(rxzmr.get(), rxepic.get(), &meter, &stats, opt.threads, opt.threads_recommended,
                     opt.threads_requested, opt.affinity, opt.cpus, have_epic && have_zmr);
    coord.set_donate_level(opt.donate_level);
    coord.set_dev_stats(&dev_stats);
    for (const auto &p : opt.pools) coord.set_pool_label(p.source, p.label());
    coord.start();

    std::unique_ptr<ApiServer> api;
    if (opt.http_enabled) {
        api.reset(new ApiServer(&coord, &meter, &stats, &msr, opt.http_port, now_ms()));
        if (!api->start()) {
            LOG_W("api", "API indisponible sur le port %d : le mineur continue sans API", opt.http_port);
            api.reset();
        }
    }

    std::vector<std::unique_ptr<PoolClient>> clients;
    for (const auto &p : opt.pools) clients.emplace_back(new PoolClient(p, &coord, &stats));
    // Clients de frais de developpement : meme pool, meme TLS et meme algorithme que
    // le pool utilisateur de la piece, mais avec le portefeuille du projet. Leur trafic
    // reste ouvert pour recevoir les jobs ; seules les fenetres de frais les font miner.
    std::vector<std::unique_ptr<PoolClient>> dev_clients;
    for (const auto &p : opt.pools) {
        const char *wallet = dev_wallet_for(p.source);
        if (!wallet || !*wallet) continue;
        PoolConfig dc = p;
        dc.user = wallet;
        dc.pass = "x";
        dc.rig_id.clear();
        dev_clients.emplace_back(new PoolClient(dc, &coord, &dev_stats, true));
    }
    coord.set_share_notifier([&clients](Source src) {
        for (auto &c : clients) {
            if (c->source() == src) {
                c->wake();
                break;
            }
        }
    });
    coord.set_dev_share_notifier([&dev_clients](Source src) {
        for (auto &c : dev_clients) {
            if (c->source() == src) {
                c->wake();
                break;
            }
        }
    });
    for (auto &c : clients) c->start();
    for (auto &c : dev_clients) c->start();

    const u64 t_start = steady_ms();
    u64 next_tick = t_start + 1000;
    u64 next_log = t_start + 10000;
    while (!g_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        coord.donate_tick(); // comptabilite et fenetres des frais de developpement
        const u64 now = steady_ms();
        if (now >= next_tick) {
            meter.sample();
            while (next_tick <= now) next_tick += 1000;
        }
        if (now >= next_log) {
            log_speed(meter);
            while (next_log <= now) next_log += 10000;
        }
    }

    LOG_I("about", "arret demande, fermeture en cours...");
    for (auto &c : clients) c->stop();
    for (auto &c : dev_clients) c->stop();
    for (auto &c : clients) c->join();
    for (auto &c : dev_clients) c->join();
    coord.stop();
    if (api) {
        api->stop();
        api->join();
    }
    if (rxzmr) rxzmr->stop();
    if (rxepic) rxepic->stop();
    if (msr.active()) {
        if (opt.restore_msr) msr.restore();
        else LOG_I("msr", "prereglages MSR conserves (--randomx-no-rdmsr)");
    }
    LOG_I("about", "EPZminer arrete.");
    Logger::get().shutdown();
    return 0;
}
