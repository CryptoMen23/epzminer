#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace epz {

// Reglages des registres MSR des AMD Ryzen qui desactivent certains prechargeurs
// materiels inutiles a RandomX (acces memoire aleatoires). Un preset par
// generation, comme XMRig :
//   - Zen 1 / Zen 2 (famille 0x17)          -> ryzen_17h
//   - Zen 3        (famille 0x19, modele != 0x61/0x75) -> ryzen_19h
//   - Zen 4        (famille 0x19, 0x61/0x75) -> ryzen_19h_zen4
//   - Zen 5        (famille 0x1A)            -> ryzen_1Ah_zen5 (memes valeurs Zen 4)
// Quatre registres par CPU logique ; les valeurs d'origine sont sauvegardees puis
// restaurees a l'arret propre du mineur.
class MsrTuner {
public:
    struct Entry {
        uint32_t reg;
        uint64_t value;
        uint64_t mask;
    };

    // Detecte le CPU et applique le preset. Renvoie false (sans arreter le
    // mineur) si le CPU n'est pas concerne ou si /dev/cpu/N/msr est inaccessible.
    bool apply(std::string &message);
    void restore();
    bool active() const { return !saved_.empty(); }
    bool applied() const { return applied_; }
    int registers_changed() const { return changed_; }
    int cpus_opened() const { return cpus_total_; }
    const std::string &preset_name() const { return preset_name_; }
    const std::string &cpu_desc() const { return cpu_desc_; }

private:
    struct Saved {
        int cpu;
        uint32_t reg;
        uint64_t old_value;
    };
    std::vector<Saved> saved_;
    int changed_ = 0;
    int cpus_total_ = 0;
    bool applied_ = false;
    std::string preset_name_ = "desactive";
    std::string cpu_desc_;
};

} // namespace epz
