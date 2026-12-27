#pragma once

#include <string>
#include <vector>

namespace epz {

// Plan de threads calcule a partir de la topologie CPU (sysfs Linux) :
//   - recommended : nombre de threads conseille, comme XMRig : 2 Mo de cache L3
//     par thread de minage RandomX (un domaine L3 = un CCD sur Ryzen), plafonne
//     par le nombre de CPU logiques du domaine ;
//   - cpus : ordre d'affinite recommande (longueur = nombre de CPU logiques
//     autorises) : d'abord les threads recommandes (coeurs physiques d'abord,
//     puis leurs freres SMT si le cache L3 le permet), puis le reste.
struct ThreadPlan {
    int recommended = 1;
    int logical = 1;
    int physical = 1;
    int effective = 1;
    std::string source = "defaut";
    std::vector<int> cpus;
};

// requested <= 0 : automatique (recommended, eventuellement reduit par hint_percent).
// requested > 0  : nombre demande, plafonne a recommended sauf si force est vrai
//                  (dans tous les cas plafonne au nombre de CPU logiques autorises).
ThreadPlan plan_threads(int requested, bool force, int hint_percent);

} // namespace epz
