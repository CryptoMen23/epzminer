#pragma once

#include "core.h"
#include "donate.h"
#include "json.h"
#include "net.h"
#include "rx.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace epz {

struct PoolConfig {
    Source source = Source::None;
    Algo algo = Algo::None;
    std::string host;
    int port = 0;
    bool tls = false;
    std::string tls_fingerprint; // empreinte SHA-256 du certificat (hex 64) ou vide
    std::string user;
    std::string pass = "x";
    std::string rig_id;

    std::string label() const { return host + ":" + std::to_string(port); }
};

// Chef d'orchestre : choisit le job actif (EPIC rx/epic pendant les blocs RandomX
// d'Epic Cash, sinon repli Zecnero rx/zecnero2), pilote les threads de minage et les files
// de partages vers les clients de pool.
class Coordinator {
public:
    Coordinator(RxVariant *rxzmr, RxVariant *rxepic, HashrateMeter *meter, Stats *stats,
                int threads, int threads_recommended, int threads_requested,
                bool affinity, const std::vector<int> &ordered_cpus, bool dual_mode);
    ~Coordinator();

    void start();
    void stop();

    // Etat des connexions (appelé par les clients de pool).
    void set_pool_label(Source src, const std::string &label);
    void set_pool_up(Source src);
    void set_pool_down(Source src);

    // Job EPIC (notification du nœud). `job` n'est non nul que pour un bloc RandomX.
    // `seed_hex` est fourni pour tous les blocs (préchauffe du dataset rx/epic).
    void on_epic_status(bool randomx, const std::shared_ptr<Job> &job, const std::string &algorithm,
                        u64 height, u64 diff, const std::string &seed_hex);

    // Job ZMR (Zecnero, repli).
    void on_zmr_job(const std::shared_ptr<Job> &job);

    // Partages produits par les threads de minage.
    void submit(Share &&share);
    bool try_pop_share(Source src, Share &out);
    void clear_shares(Source src);

    // Notifie le client du pool concerne des qu'un partage est en file (reveil
    // immediat du thread reseau au lieu d'attendre son cycle de lecture).
    void set_share_notifier(std::function<void(Source)> cb);

    // Frais de developpement : jobs et partages des clients "frais" (separes des
    // pools et statistiques utilisateur). Le niveau (1..50 %) est fixe avant start().
    void set_donate_level(int level);
    void set_dev_stats(Stats *dev_stats) { dev_stats_ = dev_stats; }
    void set_dev_share_notifier(std::function<void(Source)> cb);
    void set_dev_pool_up(Source src);
    void set_dev_pool_down(Source src);
    void on_dev_epic_status(bool randomx, const std::shared_ptr<Job> &job, const std::string &algorithm,
                            u64 height, u64 diff);
    void on_dev_zmr_job(const std::shared_ptr<Job> &job);
    bool try_pop_dev_share(Source src, Share &out);
    void clear_dev_shares(Source src);
    // A appeler periodiquement (boucle principale) : comptabilise le temps de minage
    // utilisateur / frais et ouvre ou ferme les fenetres de frais.
    void donate_tick();

    void wait_for_change(int timeout_ms);

    struct Status {
        bool dual = false;
        bool epic_configured = false, zmr_configured = false;
        bool epic_up = false, zmr_up = false, epic_rx = false;
        std::string epic_label, zmr_label;
        std::string epic_algo;
        Source active = Source::None;
        std::string active_job_id, active_pool, active_algo;
        u64 active_height = 0, active_diff = 0, active_generation = 0, job_age_ms = 0;
        u64 switch_count = 0;
        u64 last_switch_age_ms = 0;
        u64 epic_ms = 0, zmr_ms = 0; // temps de minage cumules (session) par source
        bool active_dev = false;     // job actif = job de frais de developpement
        // Frais de developpement.
        int donate_level = kDonateDefaultLevel;
        bool donate_active = false;
        Source donate_source = Source::None; // piece minee dans la fenetre de frais en cours
        u64 donate_debt_ms = 0, donate_paid_ms = 0, donate_user_ms = 0, donate_windows = 0;
        u64 donate_ok = 0, donate_ko = 0;
        bool dev_epic_up = false, dev_zmr_up = false;
        u64 epic_height = 0, epic_diff = 0;
        u64 zmr_height = 0, zmr_diff = 0;
        bool epic_loaded = false, epic_ready = false, epic_full_mem = false, epic_huge = false;
        bool zmr_loaded = false, zmr_ready = false, zmr_full_mem = false, zmr_huge = false;
        bool epic_initializing = false, zmr_initializing = false;
        std::string epic_seed, zmr_seed;
        int threads = 0;
        int threads_recommended = 0;
        int threads_requested = 0;
    };
    Status status() const;

    int thread_count() const { return threads_; }

private:
    void worker_main(int index);
    void recompute_locked();
    void dispatch_locked(const std::shared_ptr<Job> &job, Source source);
    void wake_pools();
    std::shared_ptr<Job> dev_job_locked(Source &src) const;
    void end_donate_window_locked(const char *reason);

    RxVariant *rxzmr_ = nullptr;
    RxVariant *rxepic_ = nullptr;
    HashrateMeter *meter_ = nullptr;
    Stats *stats_ = nullptr;
    int threads_ = 1;
    int threads_recommended_ = 0;
    int threads_requested_ = 0;
    bool affinity_ = true;
    bool dual_ = false;
    std::vector<int> allowed_cpus_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::shared_ptr<Job> current_;
    Source current_source_ = Source::None;
    std::shared_ptr<Job> epic_job_;
    std::shared_ptr<Job> zmr_job_;
    bool epic_up_ = false, zmr_up_ = false, epic_rx_ = false;
    std::string epic_label_, zmr_label_;
    std::string epic_algo_;
    bool epic_seen_ = false;
    u64 epic_height_ = 0, epic_diff_ = 0;
    u64 zmr_height_ = 0, zmr_diff_ = 0;
    u64 generation_counter_ = 0;
    std::atomic<u64> active_generation_{0};
    int turn_state_ = -1; // -1 inconnu, 0 repli/ProgPoW, 1 Epic RandomX
    u64 current_since_ms_ = 0;
    u64 switch_count_ = 0;
    u64 duty_epic_ms_ = 0, duty_zmr_ms_ = 0;
    u64 segment_start_ms_ = 0;
    Source segment_source_ = Source::None;
    u64 last_switch_ms_ = 0;
    std::function<void(Source)> share_notifier_;
    std::function<void(Source)> dev_share_notifier_;

    // Frais de developpement.
    Stats *dev_stats_ = nullptr;
    DonateLedger ledger_;
    bool donate_active_ = false;
    bool dev_epic_up_ = false, dev_zmr_up_ = false;
    std::shared_ptr<Job> dev_epic_job_, dev_zmr_job_;
    u64 donate_last_tick_ms_ = 0;
    u64 donate_stall_since_ms_ = 0;
    u64 donate_window_dev_ms_ = 0;

    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    std::deque<Share> epic_queue_, zmr_queue_;
    std::deque<Share> dev_epic_queue_, dev_zmr_queue_;

    std::atomic<bool> running_{false};
    std::vector<std::thread> workers_;
};

// Client de pool : une connexion TCP/TLS, protocole EPIC (IniAku) ou ZMR (stratum XMRig/Zecnero).
class PoolClient {
public:
    // dev = true : client des frais de developpement (portefeuille du projet, jobs
    // et partages routes vers les files "frais" du coordinateur).
    PoolClient(PoolConfig cfg, Coordinator *coord, Stats *stats, bool dev = false);
    ~PoolClient();

    PoolClient(const PoolClient &) = delete;
    PoolClient &operator=(const PoolClient &) = delete;

    void start();
    void stop();
    void join();

    Source source() const { return cfg_.source; }
    // Reveille le thread reseau (nouveau partage en file d'attente).
    void wake();

private:
    struct Pending {
        Source source = Source::None;
        u64 diff = 0;
        u64 sent_ms = 0;
        std::string job_id;
    };

    void run();
    bool interruptible_sleep(int ms);
    void process_buffer();
    void handle_line(const std::string &line);
    void handle_epic(const Json &doc);
    void handle_zmr(const Json &doc);
    void parse_epic_job(const Json *params);
    void parse_zmr_job(const Json *params);
    void send_epic_login();
    void send_zmr_login();
    void drain_submits();
    void send_epic_submit(const Share &share);
    void send_zmr_submit(const Share &share);
    bool send_json(const Json &doc);
    void finish_pending(u64 seq, bool accepted, const std::string &error);
    void fail_all_pending(const std::string &reason);
    u64 next_seq() { return next_seq_++; }

    PoolConfig cfg_;
    Coordinator *coord_ = nullptr;
    Stats *stats_ = nullptr;
    bool dev_ = false;
    std::string log_label_; // cfg_.label(), suffixe " [frais]" pour un client de frais

    Stream stream_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    socket_t wake_pipe_[2] = {kInvalidSocket, kInvalidSocket};

    std::string line_buf_;
    std::string rpc_id_;
    bool logged_in_ = false;
    bool want_close_ = false;
    bool keepalive_ = false;
    u64 next_seq_ = 1;
    u64 connect_ms_ = 0;
    u64 last_recv_ms_ = 0;
    u64 last_keepalive_ms_ = 0;
    u32 epic_nonce_high_ = 0;
    std::map<u64, Pending> pending_;
    std::string last_epic_key_;
    std::string last_zmr_key_;
};

// Analyse de cible stratum XMRig/Zecnero (hex 4 ou 8 octets) -> cible 64 bits + difficulté.
bool parse_zmr_target(const std::string &target_hex, u64 &target, u64 &diff);

// Message de job EPIC décodé (notification "job" du nœud Epic Cash).
struct EpicJobMsg {
    std::string algorithm;
    bool randomx = false;
    u64 height = 0;
    u64 job_id = 0;
    u64 diff = 0;
    std::string seed_hex;          // epochs[0][2] (64 caractères hex) si présent
    std::shared_ptr<Job> job;      // non nul uniquement pour un bloc RandomX exploitable
    std::string error;             // message si le message est inexploitable
};

// Décodage pur (sans réseau) d'une notification de job EPIC.
bool parse_epic_job_message(const Json *params, u32 nonce_high, const std::string &pool_label, EpicJobMsg &out);

// Décodage pur d'un job ZMR (stratum XMRig/Zecnero, rx/zecnero2, blob 140 octets).
bool parse_zmr_job_message(const Json *params, const std::string &pool_label, std::shared_ptr<Job> &job, std::string &error);

// Tests de régression hors ligne : décodage des jobs EPIC/ZMR, cibles, JSON. Retourne 0 si OK.
int run_protocol_tests();

} // namespace epz
