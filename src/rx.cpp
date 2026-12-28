#include "rx.h"
#include "log.h"
#include "platform.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

namespace epz {

bool RxApi::load(const std::string &path, std::string &error)
{
    unload();
    std::string lerr;
    handle = lib_open(path, &lerr);
    if (!handle) {
        error = "chargement de " + path + " impossible : " + (lerr.empty() ? "erreur inconnue" : lerr);
        return false;
    }

    auto sym = [&](const char *name, auto &dst) -> bool {
        void *p = lib_sym(handle, name);
        if (!p) {
            error = std::string("symbole manquant dans ") + path + " : " + name;
            return false;
        }
        dst = reinterpret_cast<std::remove_reference_t<decltype(dst)>>(p);
        return true;
    };

    if (!sym("randomx_get_flags", get_flags) ||
        !sym("randomx_alloc_cache", alloc_cache) ||
        !sym("randomx_init_cache", init_cache) ||
        !sym("randomx_release_cache", release_cache) ||
        !sym("randomx_alloc_dataset", alloc_dataset) ||
        !sym("randomx_dataset_item_count", dataset_item_count) ||
        !sym("randomx_init_dataset", init_dataset) ||
        !sym("randomx_release_dataset", release_dataset) ||
        !sym("randomx_create_vm", create_vm) ||
        !sym("randomx_destroy_vm", destroy_vm) ||
        !sym("randomx_calculate_hash", calculate_hash) ||
        !sym("randomx_calculate_hash_first", hash_first) ||
        !sym("randomx_calculate_hash_next", hash_next) ||
        !sym("randomx_calculate_hash_last", hash_last)) {
        unload();
        return false;
    }
    // Symbole optionnel : present dans la bibliotheque RandomX v2 (rx/zecnero2).
    void *pc = lib_sym(handle, "randomx_calculate_commitment");
    commitment = pc ? reinterpret_cast<void (*)(const void *, size_t, const void *, void *)>(pc) : nullptr;
    return true;
}

void RxApi::unload()
{
    if (handle) {
        lib_close(handle);
        handle = nullptr;
    }
}

void rx_init_dataset_parallel(const RxApi &api, randomx_dataset *dataset, randomx_cache *cache, int threads)
{
    const unsigned long items = api.dataset_item_count();
    const int n = std::max(1, std::min<int>(threads, static_cast<int>(std::max(1UL, items))));
    if (n <= 1) {
        api.init_dataset(dataset, cache, 0, items);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(n - 1));
    for (int i = 1; i < n; ++i) {
        const unsigned long start = static_cast<unsigned long>((static_cast<unsigned long long>(items) * i) / n);
        const unsigned long end = static_cast<unsigned long>((static_cast<unsigned long long>(items) * (i + 1)) / n);
        pool.emplace_back([&api, dataset, cache, start, end] { api.init_dataset(dataset, cache, start, end - start); });
    }
    const unsigned long end0 = static_cast<unsigned long>(static_cast<unsigned long long>(items) / n);
    api.init_dataset(dataset, cache, 0, end0);
    for (auto &t : pool) t.join();
}

RxVariant::RxVariant(std::string label, std::string lib_path, int init_threads, bool huge_pages, bool v2)
    : label_(std::move(label)),
      lib_path_(std::move(lib_path)),
      init_threads_(std::max(1, init_threads)),
      huge_pages_(huge_pages),
      v2_(v2)
{
}

RxVariant::~RxVariant()
{
    stop();
    if (api_.release_dataset && dataset_) api_.release_dataset(dataset_);
    if (api_.release_cache && cache_) api_.release_cache(cache_);
    dataset_ = nullptr;
    cache_ = nullptr;
    api_.unload();
}

bool RxVariant::load(std::string &error)
{
    if (!api_.load(lib_path_, error)) return false;
    base_flags_ = api_.get_flags();
    vm_flags_ = base_flags_;
    return true;
}

bool RxVariant::alloc_memory(std::string &error)
{
    if (!api_.handle) {
        error = "bibliothèque RandomX non chargée";
        return false;
    }

    cache_ = nullptr;
    cache_huge_ = false;
    if (huge_pages_) {
        cache_ = api_.alloc_cache(static_cast<randomx_flags>(base_flags_ | RX_FLAG_LARGE_PAGES));
        cache_huge_ = (cache_ != nullptr);
    }
    if (!cache_) cache_ = api_.alloc_cache(base_flags_);
    if (!cache_) {
        error = label_ + " : allocation du cache RandomX (256 Mo) impossible";
        return false;
    }

    dataset_ = nullptr;
    dataset_huge_ = false;
    if (huge_pages_) {
        dataset_ = api_.alloc_dataset(static_cast<randomx_flags>(base_flags_ | RX_FLAG_LARGE_PAGES));
        dataset_huge_ = (dataset_ != nullptr);
    }
    if (!dataset_) dataset_ = api_.alloc_dataset(base_flags_);
    full_mem_ = (dataset_ != nullptr);
    vm_flags_ = static_cast<randomx_flags>(base_flags_ | (full_mem_ ? RX_FLAG_FULL_MEM : 0) | (v2_ ? RX_FLAG_V2 : 0));

    LOG_I("randomx", "%s : cache 256 Mo (hugepages: %s), dataset %s (hugepages: %s), JIT: %s, AES: %s",
          label_.c_str(), cache_huge_ ? "oui" : "non",
          full_mem_ ? "2,1 Go" : "absent (mode lent, cache seule)",
          full_mem_ ? (dataset_huge_ ? "oui" : "non") : "-",
          (base_flags_ & RX_FLAG_JIT) ? "oui" : "non",
          (base_flags_ & RX_FLAG_HARD_AES) ? "matériel" : "logiciel");

    if (!full_mem_) {
        LOG_W("randomx", "%s : dataset 2 Go indisponible, passage en mode lent (cache seule)", label_.c_str());
    }

    return true;
}

void RxVariant::start()
{
    if (init_thread_.joinable()) return;
    stop_ = false;
    init_thread_ = std::thread(&RxVariant::init_thread_main, this);
}

void RxVariant::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (init_thread_.joinable()) {
        init_thread_.join();
    }
}

void RxVariant::request_seed(const std::string &seed_hex)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ready_ && current_seed_ == seed_hex) return;
        if (has_request_ && requested_seed_ == seed_hex) return;
        requested_seed_ = seed_hex;
        has_request_ = true;
        ready_ = false;
        cv_.notify_all();
    }
    LOG_I("randomx", "%s : préparation de la graine %s…", label_.c_str(), seed_hex.substr(0, 16).c_str());
}

void RxVariant::init_thread_main()
{
    for (;;) {
        std::string seed_hex;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return stop_.load() || has_request_; });
            if (stop_.load()) return;
            seed_hex = requested_seed_;
            has_request_ = false;
            ready_ = false; // la graine courante est en cours de réécriture

            // Attendre que plus aucune VM n'utilise l'ancien dataset avant de le réécrire.
            while (users_ > 0 && !stop_.load()) {
                cv_.wait_for(lock, std::chrono::milliseconds(50));
            }
            if (stop_.load()) return;
        }

        do_init(seed_hex);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stop_.load()) return;
            if (has_request_ && requested_seed_ != seed_hex) {
                // Une graine plus récente a été demandée pendant l'initialisation : on enchaîne.
                continue;
            }
            // Toute demande en attente pour cette graine (ou aucune) est maintenant satisfaite.
            has_request_ = false;
            current_seed_ = seed_hex;
            ready_ = true;
            cv_.notify_all();
        }
    }
}

void RxVariant::do_init(const std::string &seed_hex)
{
    std::vector<u8> seed;
    if (!from_hex(seed_hex, seed) || seed.size() != 32) {
        LOG_E("randomx", "%s : graine invalide (%llu octets)", label_.c_str(), static_cast<unsigned long long>(seed.size()));
        return;
    }

    const u64 t0 = steady_ms();
    api_.init_cache(cache_, seed.data(), seed.size());
    const u64 t1 = steady_ms();

    if (full_mem_) {
        rx_init_dataset_parallel(api_, dataset_, cache_, init_threads_);
    }

    const u64 t2 = steady_ms();
    if (full_mem_) {
        const int used = std::max(1, std::min<int>(init_threads_, static_cast<int>(std::max(1UL, api_.dataset_item_count()))));
        LOG_I("randomx", "%s : dataset prêt en %llu ms (cache %llu ms, %d threads, graine %s…)",
              label_.c_str(), static_cast<unsigned long long>(t2 - t0), static_cast<unsigned long long>(t1 - t0),
              std::min(used, 1024), seed_hex.substr(0, 16).c_str());
    } else {
        LOG_I("randomx", "%s : cache prêt en %llu ms (mode lent, graine %s…)",
              label_.c_str(), static_cast<unsigned long long>(t2 - t0), seed_hex.substr(0, 16).c_str());
    }
}

bool RxVariant::acquire(const std::string &seed_hex, const std::function<bool()> &still_wanted, RxAccess &access)
{
    access.reset();
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        if (stop_.load()) return false;
        if (ready_ && current_seed_ == seed_hex) {
            ++users_;
            access.variant_ = this;
            return true;
        }
        if (still_wanted && !still_wanted()) return false;
        cv_.wait_for(lock, std::chrono::milliseconds(100));
    }
}

void RxVariant::release()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (users_ > 0) --users_;
    if (users_ == 0) cv_.notify_all();
}

randomx_vm *RxVariant::create_vm()
{
    return api_.create_vm(vm_flags_, cache_, full_mem_ ? dataset_ : nullptr);
}

void RxVariant::destroy_vm(randomx_vm *vm)
{
    if (vm) api_.destroy_vm(vm);
}

bool RxVariant::ready_for(const std::string &seed_hex) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_ && current_seed_ == seed_hex;
}

std::string RxVariant::current_seed() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_ ? current_seed_ : std::string();
}

bool RxVariant::is_ready() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_;
}

bool RxVariant::initializing() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return has_request_ || (!ready_ && !current_seed_.empty());
}

std::string RxVariant::pending_seed() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return requested_seed_;
}

struct SelfTestVector {
    const char *name;
    const char *key;
    const char *input;
    const char *hash;
    const char *commitment;
};

#include "zmr_vectors.h"

namespace {

bool self_test_one(const std::string &label, const std::string &path, bool v2, const u8 *key, size_t key_size,
                   const u8 *input, size_t input_size, const std::string &expected_hash,
                   const std::string &expected_commitment, bool all_ok)
{
    RxApi api;
    std::string err;
    if (!api.load(path, err)) {
        std::printf("[FAIL] %s : %s\n", label.c_str(), err.c_str());
        return false;
    }
    if (v2 && !api.commitment) {
        std::printf("[FAIL] %s : randomx_calculate_commitment absent de la bibliotheque\n", label.c_str());
        api.unload();
        return false;
    }
    randomx_flags flags = api.get_flags();
    randomx_cache *cache = api.alloc_cache(flags);
    if (!cache) {
        std::printf("[FAIL] %s : allocation cache impossible\n", label.c_str());
        api.unload();
        return false;
    }
    api.init_cache(cache, key, key_size);
    randomx_vm *vm = api.create_vm(static_cast<randomx_flags>(flags | (v2 ? RX_FLAG_V2 : 0)), cache, nullptr);
    if (!vm) {
        std::printf("[FAIL] %s : création VM impossible\n", label.c_str());
        api.release_cache(cache);
        api.unload();
        return false;
    }
    u8 out[32] = {};
    api.calculate_hash(vm, input, input_size, out);
    const std::string got = to_hex(out, sizeof(out));
    const bool hash_ok = (got == expected_hash);
    std::printf("[%s] %-7s %-22s hash = %s\n", hash_ok ? " OK " : "FAIL", label.c_str(),
                v2 ? "(rx/zecnero2)" : "", got.c_str());
    if (!hash_ok) {
        std::printf("       attendu = %s\n", expected_hash.c_str());
        all_ok = false;
    }

    bool com_ok = true;
    if (v2) {
        u8 com[32] = {};
        api.commitment(input, input_size, out, com);
        const std::string cgot = to_hex(com, sizeof(com));
        com_ok = (cgot == expected_commitment);
        std::printf("[%s] %-7s %-22s commitment = %s\n", com_ok ? " OK " : "FAIL", label.c_str(), "", cgot.c_str());
        if (!com_ok) {
            std::printf("       attendu = %s\n", expected_commitment.c_str());
            all_ok = false;
        }
    }

    // Le pipeline first/next (utilisé par les threads de minage) doit donner exactement
    // le même hash (et le même commitment en v2) que calculate_hash.
    u8 out_a[32] = {};
    api.hash_first(vm, input, input_size);
    api.hash_next(vm, input, input_size, out_a);
    bool pipe_ok = (to_hex(out_a, sizeof(out_a)) == got);
    if (v2 && pipe_ok) {
        u8 com[32] = {};
        api.commitment(input, input_size, out_a, com);
        pipe_ok = (to_hex(com, sizeof(com)) == expected_commitment);
    }
    std::printf("[%s] %-7s pipeline first/next identique a calculate_hash%s\n", pipe_ok ? " OK " : "FAIL",
                label.c_str(), v2 ? " (hash + commitment)" : "");
    if (!pipe_ok) all_ok = false;

    api.destroy_vm(vm);
    api.release_cache(cache);
    api.unload();
    return all_ok;
}

} // namespace

int run_self_test(const std::string &lib_dir)
{
    bool all_ok = true;

    // rx/epic : vecteur de régression historique (clé nulle, entrée de 128 octets nuls).
    {
        u8 key[32] = {};
        u8 input[128] = {};
        all_ok = self_test_one("rx/epic", lib_dir + "/" + rx_lib_file("libepzminer_rxepic"), false, key, sizeof(key), input,
                               sizeof(input), "3adb57cd3a05db9dd2139472dbbf647a3133e04353b8324969ff3ae62314e8f4",
                               std::string(), all_ok);
    }

    // rx/zecnero2 : vecteurs officiels Zecnero (RandomX v2 + sel ZecneroRX\x01 + commitment).
    for (const auto &vec : kVectorsZmr) {
        std::vector<u8> key, input;
        if (!from_hex(vec.key, key) || !from_hex(vec.input, input)) {
            std::printf("[FAIL] rx/zecnero2 %s : vecteur illisible\n", vec.name);
            all_ok = false;
            continue;
        }
        const u8 dummy = 0;
        all_ok = self_test_one("rx/zecnero2", lib_dir + "/" + rx_lib_file("libepzminer_rxzmr"), true, key.data(), key.size(),
                               input.empty() ? &dummy : input.data(), input.size(), vec.hash, vec.commitment, all_ok);
    }

    std::printf("%s\n", all_ok ? "Auto-test RandomX : OK" : "Auto-test RandomX : ÉCHEC");
    return all_ok ? 0 : 1;
}

} // namespace epz
