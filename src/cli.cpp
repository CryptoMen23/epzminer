#include "cli.h"
#include "topology.h"
#include "log.h"
#include "util.h"
#include "version.h"

#include <algorithm>
#include <cstdio>
#include <unistd.h>

namespace epz {

namespace {

struct RawPool {
    std::string url;
    std::string algo;
    std::string user;
    std::string pass;
    bool has_pass = false;
    bool tls = false;
    std::string coin;
    std::string fingerprint; // empreinte TLS (hex 64) ou vide
};

const char *kZecneroTlsFingerprint = "7b9008238d300004c54c1aa4652eaeca6a75263f0bbc0fb37216f329b5fbeb19";

bool parse_algo(const std::string &raw, Algo &algo)
{
    const std::string s = lower(trim(raw));
    if (s == "rx/epic" || s == "rx/epiccash" || s == "epic" || s == "epiccash") {
        algo = Algo::RxEpic;
        return true;
    }
    // Zecnero mainnet : rx/zecnero2 (RandomX v2 + sel ZecneroRX\x01). rx/zecnero (v1,
    // testnet) et rx/0 (Monero) ne sont pas pris en charge par EPZminer.
    if (s == "rx/zecnero2" || s == "randomx/zecnero2" || s == "rx/zmr2" ||
        s == "zecnero2" || s == "zecnero" || s == "zmr") {
        algo = Algo::RxZmr2;
        return true;
    }
    return false;
}

bool parse_coin(const std::string &raw, Algo &algo)
{
    const std::string s = upper(trim(raw));
    if (s == "EPIC" || s == "EPIC-CASH" || s == "EPICCASH" || s == "EPIC_CASH") {
        algo = Algo::RxEpic;
        return true;
    }
    if (s == "ZMR" || s == "ZECNERO" || s == "ZECNERO2" || s == "RXZMR" || s == "RXZMR2") {
        algo = Algo::RxZmr2;
        return true;
    }
    return false;
}

bool parse_pool_url(const std::string &raw, bool tls_flag, std::string &host, int &port, bool &tls, std::string &error)
{
    std::string s = trim(raw);
    if (s.empty()) {
        error = "URL vide";
        return false;
    }
    tls = tls_flag;
    host.clear();
    port = 0;
    std::string rest = s;
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) {
        const std::string sc = lower(s.substr(0, scheme));
        rest = s.substr(scheme + 3);
        if (sc == "stratum+tcp" || sc == "stratum" || sc == "tcp") {
            // TCP en clair
        } else if (sc == "stratum+ssl" || sc == "stratum+tls" || sc == "ssl" || sc == "tls") {
            tls = true;
        } else {
            error = "schema d'URL non pris en charge (" + sc + "://)";
            return false;
        }
    }
    const size_t slash = rest.find('/');
    if (slash != std::string::npos) rest = rest.substr(0, slash);
    if (rest.empty()) {
        error = "hote manquant";
        return false;
    }

    std::string port_str;
    if (rest[0] == '[') {
        const size_t close = rest.find(']');
        if (close == std::string::npos) {
            error = "adresse IPv6 invalide";
            return false;
        }
        host = rest.substr(1, close - 1);
        if (close + 1 < rest.size() && rest[close + 1] == ':') port_str = rest.substr(close + 2);
    } else {
        const size_t first = rest.find(':');
        const size_t last = rest.rfind(':');
        if (first != std::string::npos && first == last) {
            host = rest.substr(0, first);
            port_str = rest.substr(first + 1);
        } else {
            host = rest; // pas de port (ou IPv6 sans crochets : on refuse via le test ci-dessous)
        }
    }
    if (host.empty()) {
        error = "hote manquant";
        return false;
    }
    if (!port_str.empty()) {
        bool ok = false;
        const int p = parse_int(port_str, 0, &ok);
        if (!ok || p <= 0 || p > 65535) {
            error = "port invalide (" + port_str + ")";
            return false;
        }
        port = p;
    }
    return true;
}

} // namespace

bool parse_options(int argc, char **argv, Options &opt, std::string &error)
{
    opt = Options{};
    error.clear();

    std::vector<RawPool> raws;
    std::string def_user, def_pass, def_algo, pending_coin, def_fingerprint;
    bool def_tls = false;
    bool have_pending_coin = false;
    int hint = 0;

    auto take_value = [&](const std::string &name, bool has_inline, const std::string &inline_val, int &i,
                          std::string &out) -> bool {
        if (has_inline) {
            out = inline_val;
            return true;
        }
        if (i < argc) {
            out = argv[i] ? argv[i] : "";
            ++i;
            return true;
        }
        error = "valeur manquante pour " + name;
        return false;
    };

    int i = 1;
    while (i < argc) {
        std::string tok = argv[i] ? argv[i] : "";
        ++i;
        // Jetons parasites (arguments vides ou "\") parfois ajoutes par les lanceurs.
        if (tok.empty() || tok.find_first_not_of(" \t\r\n") == std::string::npos || tok == "\\") continue;

        std::string name = tok;
        std::string inline_val;
        bool has_inline = false;
        if (starts_with(tok, "--")) {
            const size_t eq = tok.find('=');
            if (eq != std::string::npos) {
                name = tok.substr(0, eq);
                inline_val = tok.substr(eq + 1);
                has_inline = true;
            }
        }

        std::string v;
        if (name == "-o" || name == "--url" || name == "--pool") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            RawPool p;
            p.url = trim(v);
            p.user = def_user;
            p.pass = def_pass;
            p.has_pass = !def_pass.empty();
            p.tls = def_tls;
            p.fingerprint = def_fingerprint;
            if (have_pending_coin) {
                p.coin = pending_coin;
                have_pending_coin = false;
                pending_coin.clear();
            }
            if (raws.empty() && !def_algo.empty()) p.algo = def_algo;
            raws.push_back(std::move(p));
        } else if (name == "-a" || name == "--algo" || name == "--algorithm") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            if (!raws.empty()) raws.back().algo = trim(v);
            else def_algo = trim(v);
        } else if (name == "-u" || name == "--user" || name == "--wallet") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            if (!raws.empty()) raws.back().user = trim(v);
            else def_user = trim(v);
        } else if (name == "-p" || name == "--pass" || name == "--password") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            if (!raws.empty()) {
                raws.back().pass = trim(v);
                raws.back().has_pass = true;
            } else {
                def_pass = trim(v);
            }
        } else if (name == "--coin") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            pending_coin = trim(v);
            have_pending_coin = true;
        } else if (name == "--tls" || name == "--ssl") {
            if (!raws.empty()) raws.back().tls = true;
            else def_tls = true;
        } else if (name == "--no-tls") {
            if (!raws.empty()) raws.back().tls = false;
            else def_tls = false;
        } else if (name == "--tls-fingerprint") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            const std::string fp = Stream::normalize_fingerprint(v);
            if (fp.empty()) {
                error = "empreinte TLS invalide pour --tls-fingerprint (attendu : SHA-256 du certificat, 64 caracteres hex)";
                return false;
            }
            if (!raws.empty()) raws.back().fingerprint = fp;
            else def_fingerprint = fp;
        } else if (name == "-t" || name == "--threads") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (!ok || n < 1) {
                LOG_W("cli", "valeur de threads invalide (%s), ignoree", v.c_str());
            } else {
                opt.threads = std::min(n, 4096);
            }
        } else if (name == "--threads-force" || name == "--force-threads") {
            std::string val = "1";
            if (has_inline) val = inline_val;
            const std::string lv = lower(trim(val));
            opt.threads_force = !(lv == "0" || lv == "false" || lv == "off" || lv == "no" || lv == "none");
        } else if (name == "--cpu-max-threads-hint") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (ok && n >= 1) hint = std::min(n, 100);
            else LOG_W("cli", "valeur de --cpu-max-threads-hint invalide (%s), ignoree", v.c_str());
        } else if (name == "--randomx-init") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (ok && n >= 1) opt.init_threads = std::min(n, 1024);
        } else if (name == "--cpu-affinity") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 1, &ok);
            opt.affinity = ok ? (n != 0) : true;
        } else if (name == "--huge-pages" || name == "--hugepages") {
            opt.huge_pages = true;
        } else if (name == "--no-huge-pages" || name == "--no-hugepages") {
            opt.huge_pages = false;
        } else if (name == "--randomx-wrmsr") {
            std::string val = "1";
            if (has_inline) {
                val = inline_val;
            } else if (i < argc && argv[i] && argv[i][0] != '-') {
                val = argv[i];
                ++i;
            }
            const std::string lv = lower(trim(val));
            opt.msr = !(lv == "-1" || lv == "0" || lv == "false" || lv == "off" || lv == "no" || lv == "none");
        } else if (name == "--randomx-no-rdmsr") {
            opt.restore_msr = false;
        } else if (name == "--randomx-cache-qos") {
            LOG_W("cli", "--randomx-cache-qos ignore (non pris en charge)");
        } else if (name == "--hugepage-size") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            LOG_I("cli", "--hugepage-size %s ignore (taille fixee par le systeme)", v.c_str());
        } else if (name == "--huge-pages-jit" || name == "--randomx-1gb-pages" || name == "--randomx-no-1gb-pages") {
            LOG_I("cli", "option %s acceptee (sans effet : hugepages 4 Ko / 2 Mo du systeme)", name.c_str());
        } else if (name == "--http-host") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            opt.http_host = trim(v);
        } else if (name == "--http-port" || name == "--api-port") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int p = parse_int(v, -1, &ok);
            if (!ok || p < 0 || p > 65535) {
                error = "port d'API invalide : " + v;
                return false;
            }
            if (p > 0) {
                opt.http_port = p;
                opt.http_enabled = true;
            }
        } else if (name == "--api-enable" || name == "--http-enabled" || name == "--http-enable") {
            opt.http_enabled = true;
            if (opt.http_port == 0) opt.http_port = 4444;
        } else if (name == "--http-access-token" || name == "--http-no-restricted") {
            if (name == "--http-access-token") {
                if (!take_value(name, has_inline, inline_val, i, v)) return false;
            }
            LOG_W("cli", "%s ignore : l'API EPZminer ecoute uniquement sur 127.0.0.1, sans jeton", name.c_str());
        } else if (name == "--log-file") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            if (v == "/dev/null" || v == "stdout" || v == "-") {
                LOG_I("cli", "--log-file %s ignore : le journal reste sur la sortie standard", v.c_str());
            } else if (!v.empty()) {
                opt.log_file = v;
            }
        } else if (name == "--no-color") {
            opt.no_color = true;
        } else if (name == "--color") {
            opt.no_color = false;
        } else if (name == "--debug" || name == "-v") {
            opt.debug = true;
        } else if (name == "--rig-id") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            opt.rig_id = trim(v);
        } else if (name == "--donate-level") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (!ok) {
                LOG_W("cli", "valeur de --donate-level invalide (%s), ignoree (defaut : %d %%)", v.c_str(),
                      kDonateDefaultLevel);
            } else if (n < kDonateMinLevel) {
                opt.donate_level = kDonateMinLevel;
                LOG_W("cli", "frais de developpement : minimum %d %% (--donate-level %s -> %d %%)",
                      kDonateMinLevel, v.c_str(), opt.donate_level);
            } else if (n > kDonateMaxLevel) {
                opt.donate_level = kDonateMaxLevel;
                LOG_W("cli", "frais de developpement : maximum %d %% (--donate-level %s -> %d %%)",
                      kDonateMaxLevel, v.c_str(), opt.donate_level);
            } else {
                opt.donate_level = n;
            }
        } else if (name == "--no-donate" || name == "--no-fee") {
            // EPZminer applique des frais de developpement (1 % minimum, comme XMRig) :
            // l'option est acceptee pour la compatibilite des lanceurs mais ignoree.
            LOG_W("cli", "%s ignore : EPZminer applique des frais de developpement (%d %% par defaut, minimum %d %%)",
                  name.c_str(), kDonateDefaultLevel, kDonateMinLevel);
        } else if (name == "--version" || name == "-V") {
            opt.version = true;
        } else if (name == "--help" || name == "-h") {
            opt.help = true;
        } else if (name == "--self-test") {
            opt.self_test = true;
        } else if (name == "--dry-run" || name == "--check-config") {
            opt.dry_run = true;
        } else if (name == "--benchmark") {
            opt.benchmark = true;
        } else if (name == "--benchmark-time") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (ok && n >= 1) opt.bench_seconds = std::min(n, 3600);
        } else if (name == "--benchmark-algo") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            Algo a = Algo::None;
            if (!parse_algo(v, a)) {
                error = "algorithme de benchmark non pris en charge : " + v + " (rx/epic ou rx/zecnero2)";
                return false;
            }
            opt.bench_rxepic = (a == Algo::RxEpic);
        } else if (name == "--benchmark-threads") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            bool ok = false;
            const int n = parse_int(v, 0, &ok);
            if (ok && n >= 1) opt.bench_threads = std::min(n, 4096);
        } else if (name == "--lib-dir") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            opt.lib_dir = trim(v);
        } else if (name == "--retries" || name == "--retry-pause" || name == "--print-time" ||
                   name == "--cpu-priority" || name == "--asm" ||
                   name == "--user-agent" || name == "--proxy" || name == "--title" ||
                   name == "--tls-gen" || name == "--tls-cert" ||
                   name == "--tls-cert-key" || name == "--tls-ciphers" || name == "--tls-ciphersuites" ||
                   name == "--tls-sni" || name == "--keepalive" || name == "--daemon-poll-interval" ||
                   name == "--signal-timeout" || name == "--dns-server" || name == "--extra-dns-server") {
            if (!take_value(name, has_inline, inline_val, i, v)) return false;
            LOG_D("cli", "option %s %s ignoree (geree en interne par EPZminer)", name.c_str(), v.c_str());
        } else if (name == "--background" || name == "--cpu-no-yield" || name == "--no-rdtsc" ||
                   name == "--hwloc" || name == "--no-hwloc" || name == "--watch" ||
                   name == "--pause-on-battery" || name == "--pause-on-active" ||
                   name == "--randomx-no-numa" || name == "--syslog" ||
                   name == "--no-warnings" || name == "--no-info" || name == "--no-huge-pages-jit") {
            LOG_D("cli", "option %s ignoree", name.c_str());
        } else {
            LOG_W("cli", "option inconnue ignoree : %s", tok.c_str());
        }
    }

    // Resolution des pools.
    std::vector<PoolConfig> resolved;
    for (const auto &rp : raws) {
        if (rp.url.empty()) {
            LOG_W("cli", "pool sans URL ignore");
            continue;
        }
        std::string host, uerr;
        int port = 0;
        bool tls = false;
        if (!parse_pool_url(rp.url, rp.tls, host, port, tls, uerr)) {
            LOG_W("cli", "pool %s ignore : %s", rp.url.c_str(), uerr.c_str());
            continue;
        }
        Algo algo = Algo::None;
        bool have_algo = false;
        if (!rp.algo.empty()) {
            if (!parse_algo(rp.algo, algo)) {
                LOG_W("cli", "pool %s ignore : algorithme '%s' non pris en charge (EPZminer gere rx/epic et rx/zecnero2 uniquement)",
                      rp.url.c_str(), rp.algo.c_str());
                continue;
            }
            have_algo = true;
        } else if (!rp.coin.empty()) {
            if (parse_coin(rp.coin, algo)) {
                have_algo = true;
            } else {
                // Piece inconnue (ex. « custom » chez mmpOS) : on ne rejette pas le pool,
                // l'algorithme sera deduit de l'hote / du portefeuille ou de -a.
                LOG_W("cli", "pool %s : piece '%s' non geree par EPZminer (EPIC ou ZECNERO) ; algorithme deduit de l'hote, du portefeuille ou de -a",
                      rp.url.c_str(), rp.coin.c_str());
            }
        }
        const std::string lhost = lower(host);
        const std::string luser = lower(rp.user);
        const bool epic_hint = luser.find("@epicbox") != std::string::npos ||
                               lhost.find("epic.iniaku") != std::string::npos ||
                               lhost.find("epicbox") != std::string::npos;
        // Portefeuille Zecnero : adresse unifiee "nu1..." ; pool officiel : stratum.zecnero.org.
        const bool zmr_hint = lhost.find("zecnero") != std::string::npos ||
                              starts_with(luser, "nu1") || starts_with(luser, "nutest1");
        if (!have_algo) {
            algo = zmr_hint ? Algo::RxZmr2 : Algo::RxEpic;
            LOG_I("cli", "pool %s : algorithme deduit : %s", host.c_str(), algo_name(algo));
        }
        if (algo == Algo::RxZmr2 && epic_hint) {
            LOG_W("cli", "pool %s : portefeuille/pool Epic Cash detecte, rx/zecnero2 remplace par rx/epic", host.c_str());
            algo = Algo::RxEpic;
        } else if (algo == Algo::RxEpic && zmr_hint) {
            LOG_W("cli", "pool %s : portefeuille/pool Zecnero detecte, rx/epic remplace par rx/zecnero2", host.c_str());
            algo = Algo::RxZmr2;
        }
        std::string fp = rp.fingerprint;
        if (algo == Algo::RxZmr2 && lhost == "stratum.zecnero.org") {
            // Le pool officiel Zecnero recommande le port 3334 en TLS avec certificat epingle.
            if (port == 3334 && !tls) {
                tls = true;
                LOG_I("cli", "pool %s : port 3334 du pool Zecnero officiel -> TLS active", host.c_str());
            }
            if (tls && fp.empty()) {
                fp = kZecneroTlsFingerprint;
                LOG_I("cli", "pool %s : certificat TLS officiel Zecnero epingle (%s...)", host.c_str(), fp.substr(0, 16).c_str());
            }
        }
        if (port == 0) port = (algo == Algo::RxEpic) ? 3333 : (tls ? 3334 : 3333);

        PoolConfig pc;
        pc.source = (algo == Algo::RxEpic) ? Source::Epic : Source::Zmr;
        pc.algo = algo;
        pc.host = host;
        pc.port = port;
        pc.tls = tls;
        pc.tls_fingerprint = tls ? fp : std::string();
        pc.user = rp.user;
        pc.pass = rp.has_pass ? rp.pass : (rp.pass.empty() ? std::string("x") : rp.pass);
        pc.rig_id = opt.rig_id;
        if (pc.user.empty()) {
            LOG_W("cli", "pool %s (%s) : aucun portefeuille (--user/-u) fourni", pc.label().c_str(), algo_name(algo));
        }
        resolved.push_back(pc);
    }

    // Un seul pool par source ; le premier valide gagne. EPIC est le pool principal.
    std::vector<PoolConfig> pools;
    for (const auto &pc : resolved) {
        bool dup = false;
        for (const auto &p : pools) {
            if (p.source == pc.source) dup = true;
        }
        if (dup) {
            LOG_W("cli", "pool %s (%s) ignore : un pool %s est deja configure", pc.label().c_str(),
                  algo_name(pc.algo), source_name(pc.source));
            continue;
        }
        pools.push_back(pc);
    }
    std::stable_sort(pools.begin(), pools.end(), [](const PoolConfig &a, const PoolConfig &b) {
        return a.source == Source::Epic && b.source != Source::Epic;
    });
    opt.pools = pools;

    // Threads : plan calcule sur la topologie (2 Mo de cache L3 par thread de
    // minage RandomX, comme XMRig ; un 3900X = 16 threads, un 5950X/7950X = 32).
    // -t N est un maximum : il est plafonne a la recommandation sauf --threads-force.
    opt.threads_requested = opt.threads > 0 ? opt.threads : 0;
    const ThreadPlan plan = plan_threads(opt.threads_requested, opt.threads_force, hint);
    opt.threads = plan.effective;
    opt.threads_recommended = plan.recommended;
    opt.cores_physical = plan.physical;
    opt.cpus_logical = plan.logical;
    opt.cpus = plan.cpus;
    opt.threads_hint = hint;

    if (opt.http_host != "127.0.0.1" && opt.http_host != "localhost" && opt.http_host != "::1") {
        LOG_W("cli", "--http-host %s ignore : l'API EPZminer n'ecoute que sur 127.0.0.1", opt.http_host.c_str());
        opt.http_host = "127.0.0.1";
    }

    const bool offline = opt.help || opt.version || opt.self_test || opt.benchmark;
    if (!offline && opt.pools.empty()) {
        error = "aucun pool valide (exemple : -o stratum.zecnero.org:3333 -a rx/zecnero2 -u <adresse nu1...> -p x, ou -o <pool EPIC>:3333 -a rx/epic -u <portefeuille EPIC> -p x)";
        return false;
    }
    return true;
}

std::string usage_text()
{
    return
        "EPZminer " EPZMINER_VERSION " - mineur CPU original (Epic Cash rx/epic + Zecnero rx/zecnero2)\n"
        "\n"
        "Usage :\n"
        "  epzminer -o <hote:port> -a rx/epic -u <portefeuille EPIC> -p x \\\n"
        "           -o stratum.zecnero.org:3333 -a rx/zecnero2 -u <adresse nu1...> -p x [options]\n"
        "  epzminer -o stratum.zecnero.org:3333 -u <adresse nu1...> -a rx/zecnero2 -t 16   (Zecnero seul)\n"
        "  epzminer --coin EPIC --pool <hote:port> --user <portefeuille> --password x --api-port 4444 [options]\n"
        "\n"
        "Pools :\n"
        "  -o, --url, --pool <hote:port>   Ajoute un pool (stratum+tcp://, stratum+ssl:// ou hote:port).\n"
        "  -a, --algo <algo>               rx/epic (Epic Cash) ou rx/zecnero2 (Zecnero).\n"
        "  -u, --user <portefeuille>       Portefeuille / identifiant de connexion du pool courant.\n"
        "  -p, --pass, --password <pass>   Mot de passe du pool courant (defaut : x).\n"
        "      --coin <EPIC|ZECNERO>       Piece du prochain pool (style mmpOS).\n"
        "      --tls                       Active TLS pour le pool courant (ou les suivants).\n"
        "      --tls-fingerprint <hex>     Epingle le certificat TLS du pool courant (SHA-256, 64 hex).\n"
        "                                  Pour stratum.zecnero.org en TLS, l'empreinte officielle est\n"
        "                                  utilisee par defaut (port 3334 : TLS active tout seul).\n"
        "      --rig-id <id>               Identifiant de rig envoye au pool ZMR.\n"
        "\n"
        "Moteur :\n"
        "  -t, --threads <N>               Nombre maximal de threads de minage. Defaut : auto, calcule\n"
        "                                  sur le cache L3 (2 Mo par thread, comme XMRig : 16 sur un\n"
        "                                  3900X, 32 sur un 5950X / 7950X). -t N est plafonne a cette\n"
        "                                  recommandation.\n"
        "      --threads-force[=0|1]       Autorise -t N au-dela de la recommandation (SMT complet).\n"
        "      --cpu-max-threads-hint <N>  Pourcentage de la recommandation (1-100) si -t absent.\n"
        "      --cpu-affinity <0|1>        Affinite CPU des threads (defaut : 1).\n"
        "      --huge-pages / --no-huge-pages   Active/desactive les hugepages (defaut : active).\n"
        "      --randomx-init <N>          Threads d'initialisation du dataset (defaut : auto).\n"
        "      --randomx-wrmsr[=0]         Prereglage MSR AMD Zen 1/2/3/4/5 (defaut : actif ; 0 ou -1 : desactive).\n"
        "      --randomx-no-rdmsr          Ne pas restaurer les MSR d'origine a l'arret.\n"
        "      --donate-level <N>          Frais de developpement : pourcentage du temps de minage mine\n"
        "                                  pour le projet (defaut : 1, minimum : 1, maximum : 50).\n"
        "                                  --no-donate / --no-fee sont ignores (avertissement).\n"
        "\n"
        "API locale (127.0.0.1 uniquement) :\n"
        "      --api-enable                Active l'API HTTP + le tableau de bord HTML (port 4444 par defaut).\n"
        "      --api-port, --http-port <N> Port de l'API (active l'API).\n"
        "      --http-host <h>             Accepte 127.0.0.1 / localhost uniquement.\n"
        "\n"
        "Journal :\n"
        "      --log-file <fichier>        Copie le journal dans un fichier (stdout conserve).\n"
        "      --no-color                  Pas de couleurs ANSI.\n"
        "      --debug, -v                 Journal detaille (messages du pool inclus).\n"
        "\n"
        "Diagnostic :\n"
        "      --dry-run                   Affiche la configuration et quitte sans miner.\n"
        "      --self-test                 Verifie RandomX (rx/epic, rx/zecnero2 + vecteurs officiels) et le protocole.\n"
        "      --benchmark [--benchmark-time N] [--benchmark-algo rx/epic|rx/zecnero2]\n"
        "                                  Mesure le hashrate localement, sans pool.\n"
        "      --lib-dir <dossier>         Dossier des bibliotheques libepzminer_rx*.so.\n"
        "  -V, --version                   Version.   -h, --help   Cette aide.\n"
        "\n"
        "Le pool EPIC est le pool principal (rx/epic) ; le pool Zecnero (rx/zecnero2) sert de\n"
        "repli pendant les blocs Epic Cash non-RandomX. Sans pool EPIC, EPZminer mine Zecnero\n"
        "seul. Les deux connexions restent ouvertes en permanence.\n";
}

} // namespace epz
