#pragma once

#include "util.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace epz {

enum class Source { None = 0, Epic = 1, Zmr = 2 };
enum class Algo { None = 0, RxEpic = 1, RxZmr2 = 2 };

inline const char *source_name(Source s)
{
    switch (s) {
    case Source::Epic: return "EPIC";
    case Source::Zmr:  return "ZMR";
    default:           return "aucun";
    }
}

inline const char *algo_name(Algo a)
{
    switch (a) {
    case Algo::RxEpic: return "rx/epic";
    case Algo::RxZmr2: return "rx/zecnero2";
    default:           return "aucun";
    }
}

// Un job de minage prêt à être haché. Les workers partagent l'objet et piochent
// leurs nonces dans l'atomique `nonce`.
struct Job {
    Source source = Source::None;
    Algo algo = Algo::None;
    bool dev = false;          // job de la fenetre de frais de developpement
    std::atomic<u64> generation{0};

    std::string id;            // identifiant lisible (EPIC "hauteur:job_id", ZMR job_id)
    std::string pool_label;    // hôte:port
    std::vector<u8> blob;
    std::array<u8, 32> seed{};
    std::string seed_hex;
    u64 diff = 0;
    u64 target = 0;
    u64 height = 0;

    // EPIC
    size_t nonce_offset = 0;
    bool epic_nonce = false;
    u32 epic_nonce_high = 0;
    u64 epic_job_id = 0;

    std::atomic<u32> nonce{0};
    u64 created_ms = 0;
};

struct Share {
    Source source = Source::None;
    bool dev = false;          // partage produit pendant une fenetre de frais
    std::string job_id;
    u64 height = 0;
    u64 epic_job_id = 0;
    u32 nonce = 0;
    u32 epic_nonce_high = 0;
    // hash : valeur comparée à la cible (EPIC : hash RandomX rx/epic ; ZMR : commitment).
    // v2_hash : pour ZMR uniquement, hash RandomX v2 brut (champ "commitment" du submit).
    std::array<u8, 32> hash{};
    std::array<u8, 32> v2_hash{};
    u64 diff = 0; // difficulté réelle du partage
    u64 job_generation = 0;
    u64 found_ms = 0; // horodatage (epoch ms) de la découverte du partage
};

// Moyenne glissante exacte sur 10 s / 60 s / 15 min à partir d'échantillons
// (horodatage, total cumulé) pris environ une fois par seconde.
class HashrateMeter {
public:
    HashrateMeter() = default;
    void add(u64 n = 1) { total_.fetch_add(n, std::memory_order_relaxed); }
    void sample();
    void get(double &r10, double &r60, double &r900, double &max10, u64 &total) const;
    u64 total() const { return total_.load(std::memory_order_relaxed); }

private:
    struct Sample {
        u64 ms;
        u64 total;
    };
    std::atomic<u64> total_{0};
    mutable std::mutex mutex_;
    std::deque<Sample> samples_;
    u64 last_sample_ms_ = 0;
    double r10_ = 0.0, r60_ = 0.0, r900_ = 0.0, max10_ = 0.0;
};

class Stats {
public:
    // log_tag : module utilise dans le journal ("cpu" pour l'utilisateur, "frais" pour les frais).
    explicit Stats(const char *log_tag = "cpu") : log_tag_(log_tag ? log_tag : "cpu") {}
    void record_accepted(Source src, u64 diff, u64 latency_ms);
    void record_rejected(Source src, u64 diff, u64 latency_ms, const std::string &reason);
    void record_lost(Source src, u64 diff, u64 latency_ms, const std::string &reason);

    u64 accepted() const { return accepted_.load(std::memory_order_relaxed); }
    u64 rejected() const { return rejected_.load(std::memory_order_relaxed); }
    u64 accepted(Source src) const { return src == Source::Epic ? epic_ok_.load() : zmr_ok_.load(); }
    u64 rejected(Source src) const { return src == Source::Epic ? epic_ko_.load() : zmr_ko_.load(); }
    u64 last_diff() const { return last_diff_.load(std::memory_order_relaxed); }
    u64 last_latency_ms() const { return last_latency_ms_.load(std::memory_order_relaxed); }
    u64 last_accepted_ms() const { return last_accepted_ms_.load(std::memory_order_relaxed); }
    std::string last_error() const;

private:
    std::atomic<u64> accepted_{0};
    std::atomic<u64> rejected_{0};
    std::atomic<u64> epic_ok_{0}, epic_ko_{0}, zmr_ok_{0}, zmr_ko_{0};
    std::atomic<u64> last_diff_{0};
    std::atomic<u64> last_latency_ms_{0};
    std::atomic<u64> last_accepted_ms_{0};
    mutable std::mutex error_mutex_;
    std::string last_error_;
    const char *log_tag_ = "cpu";
};

} // namespace epz
