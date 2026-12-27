#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace epz {

// Types opaques de l'API C RandomX.
struct randomx_cache;
struct randomx_dataset;
struct randomx_vm;
using randomx_flags = int;

constexpr int RX_FLAG_DEFAULT     = 0;
constexpr int RX_FLAG_LARGE_PAGES = 1;
constexpr int RX_FLAG_HARD_AES    = 2;
constexpr int RX_FLAG_FULL_MEM    = 4;
constexpr int RX_FLAG_JIT         = 8;
constexpr int RX_FLAG_SECURE      = 16;
constexpr int RX_FLAG_ARGON2_SSSE3 = 32;
constexpr int RX_FLAG_ARGON2_AVX2 = 64;
constexpr int RX_FLAG_V2          = 128;

// Charge dynamiquement une bibliothèque RandomX (libepzminer_rxzmr.so / libepzminer_rxepic.so).
struct RxApi {
    void *handle = nullptr;

    randomx_flags (*get_flags)() = nullptr;
    randomx_cache *(*alloc_cache)(randomx_flags) = nullptr;
    void (*init_cache)(randomx_cache *, const void *, size_t) = nullptr;
    void (*release_cache)(randomx_cache *) = nullptr;
    randomx_dataset *(*alloc_dataset)(randomx_flags) = nullptr;
    unsigned long (*dataset_item_count)() = nullptr;
    void (*init_dataset)(randomx_dataset *, randomx_cache *, unsigned long, unsigned long) = nullptr;
    void (*release_dataset)(randomx_dataset *) = nullptr;
    randomx_vm *(*create_vm)(randomx_flags, randomx_cache *, randomx_dataset *) = nullptr;
    void (*destroy_vm)(randomx_vm *) = nullptr;
    void (*calculate_hash)(randomx_vm *, const void *, size_t, void *) = nullptr;
    void (*hash_first)(randomx_vm *, const void *, size_t) = nullptr;
    void (*hash_next)(randomx_vm *, const void *, size_t, void *) = nullptr;
    void (*hash_last)(randomx_vm *, void *) = nullptr;
    // RandomX v2 (rx/zecnero2) : commitment = Blake2b-256(input || hash). Optionnel.
    void (*commitment)(const void *, size_t, const void *, void *) = nullptr;

    bool load(const std::string &path, std::string &error);
    void unload();
};

class RxAccess;

// Une variante RandomX (rx/zecnero2 ou rx/epic) : cache 256 Mo + dataset ~2 Go partagés,
// ré-initialisés en arrière-plan quand la graine change. Les VM appartiennent aux threads.
class RxVariant {
public:
    RxVariant(std::string label, std::string lib_path, int init_threads, bool huge_pages, bool v2 = false);
    ~RxVariant();

    RxVariant(const RxVariant &) = delete;
    RxVariant &operator=(const RxVariant &) = delete;

    bool load(std::string &error);
    bool alloc_memory(std::string &error);
    void start();
    void stop();

    // Demande l'initialisation (asynchrone) du cache/dataset pour cette graine (hex 64).
    void request_seed(const std::string &seed_hex);

    // Bloque jusqu'à ce que la graine soit prête. still_wanted() est vérifié régulièrement
    // pour abandonner si le job actif a changé. En cas de succès, users est incrémenté.
    bool acquire(const std::string &seed_hex, const std::function<bool()> &still_wanted, RxAccess &access);

    randomx_vm *create_vm();
    void destroy_vm(randomx_vm *vm);

    const std::string &label() const { return label_; }
    const RxApi &api() const { return api_; }
    bool full_mem() const { return full_mem_; }
    bool cache_huge() const { return cache_huge_; }
    bool dataset_huge() const { return dataset_huge_; }
    bool ready_for(const std::string &seed_hex) const;
    bool is_ready() const;
    std::string current_seed() const;
    bool initializing() const;
    std::string pending_seed() const;

private:
    friend class RxAccess;

    void release();
    void init_thread_main();
    void do_init(const std::string &seed_hex);

    std::string label_;
    std::string lib_path_;
    int init_threads_ = 1;
    bool huge_pages_ = true;
    bool v2_ = false; // RandomX v2 (rx/zecnero2) : RANDOMX_FLAG_V2 sur les VM

    RxApi api_;
    randomx_flags base_flags_ = 0;
    randomx_flags vm_flags_ = 0;
    randomx_cache *cache_ = nullptr;
    randomx_dataset *dataset_ = nullptr;
    bool full_mem_ = false;
    bool cache_huge_ = false;
    bool dataset_huge_ = false;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::thread init_thread_;
    std::atomic<bool> stop_{false};

    bool ready_ = false;
    bool has_request_ = false;
    std::string current_seed_;
    std::string requested_seed_;
    int users_ = 0;
};

class RxAccess {
public:
    RxAccess() = default;
    ~RxAccess() { reset(); }
    RxAccess(const RxAccess &) = delete;
    RxAccess &operator=(const RxAccess &) = delete;

    RxAccess(RxAccess &&other) noexcept : variant_(other.variant_) { other.variant_ = nullptr; }
    RxAccess &operator=(RxAccess &&other) noexcept
    {
        if (this != &other) {
            reset();
            variant_ = other.variant_;
            other.variant_ = nullptr;
        }
        return *this;
    }

    void reset()
    {
        if (variant_) {
            variant_->release();
            variant_ = nullptr;
        }
    }
    explicit operator bool() const { return variant_ != nullptr; }
    RxVariant *operator->() const { return variant_; }
    RxVariant *get() const { return variant_; }

private:
    friend class RxVariant;
    RxVariant *variant_ = nullptr;
};

// Initialise un dataset RandomX en parallèle (découpage en plages contiguës).
void rx_init_dataset_parallel(const RxApi &api, randomx_dataset *dataset, randomx_cache *cache, int threads);

// Auto-test : rx/epic (vecteur historique) et vecteurs officiels rx/zecnero2 (hash + commitment).
int run_self_test(const std::string &lib_dir);

} // namespace epz
