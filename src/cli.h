#pragma once

#include "stratum.h"

#include <string>
#include <vector>

namespace epz {

struct Options {
    std::vector<PoolConfig> pools; // au plus un pool EPIC et un pool ZMR, EPIC en premier
    int threads = 0;               // threads effectifs (calcules par plan_threads)
    int threads_requested = 0;     // valeur de -t (0 = automatique)
    int threads_recommended = 0;   // recommandation cache L3 (comme XMRig)
    int cores_physical = 0;
    int cpus_logical = 0;
    bool threads_force = false;    // --threads-force : depasse la recommandation
    std::vector<int> cpus;         // ordre d'affinite recommande (topologie)
    int threads_hint = 0;          // pourcentage 1..100 (--cpu-max-threads-hint)
    int init_threads = 0;          // threads d'initialisation du dataset (0 = auto)
    bool affinity = true;
    bool huge_pages = true;
    bool msr = true;               // prereglage MSR AMD Zen 4/5 (--randomx-wrmsr=0 pour desactiver)
    bool restore_msr = true;       // restaure les MSR d'origine a l'arret (--randomx-no-rdmsr)
    int donate_level = 1;          // frais de developpement en % du temps de minage (1..50)
    bool http_enabled = false;
    int http_port = 0;
    std::string http_host = "127.0.0.1";
    std::string log_file;
    bool no_color = false;
    bool debug = false;
    bool dry_run = false;
    bool self_test = false;
    bool benchmark = false;
    int bench_seconds = 10;
    bool bench_rxepic = true;
    int bench_threads = 0;
    std::string lib_dir;
    std::string rig_id;
    bool help = false;
    bool version = false;
};

// Analyse la ligne de commande (style XMRig et style mmpOS). En cas d'erreur fatale,
// retourne false et renseigne `error`.
bool parse_options(int argc, char **argv, Options &out, std::string &error);
std::string usage_text();

} // namespace epz
