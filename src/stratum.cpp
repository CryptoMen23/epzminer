#include "stratum.h"
#include "log.h"
#include "util.h"
#include "version.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>

namespace epz {

namespace {

inline u32 swap32(u32 v)
{
    return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
}

inline void write_le32(u8 *p, u32 v)
{
    p[0] = static_cast<u8>(v);
    p[1] = static_cast<u8>(v >> 8);
    p[2] = static_cast<u8>(v >> 16);
    p[3] = static_cast<u8>(v >> 24);
}

// Epic Cash : la valeur d'un hash est un entier 256 bits big-endian, on lit les 8 premiers octets.
inline u64 epic_hash_value(const u8 *hash)
{
    u64 v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | hash[i];
    return v;
}

// Zecnero / XMRig : les 8 derniers octets du hash, lus en little-endian.
inline u64 zmr_hash_value(const u8 *hash)
{
    u64 v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<u64>(hash[24 + i]) << (8 * i);
    return v;
}

std::string json_error_text(const Json &doc)
{
    const Json *error = doc.find("error");
    if (!error || error->is_null()) return std::string();
    if (error->is_string()) return error->string_value();
    if (error->is_object()) {
        const Json *m = error->find("message");
        if (m && m->is_string()) return m->string_value();
    }
    return "erreur";
}

std::string json_method(const Json &doc)
{
    const Json *m = doc.find("method");
    return (m && m->is_string()) ? m->string_value() : std::string();
}

bool json_id_u64(const Json *jid, u64 &out)
{
    if (!jid) return false;
    if (jid->is_number()) {
        out = jid->u64_value();
        return true;
    }
    if (jid->is_string()) {
        bool ok = false;
        out = parse_u64(jid->string_value(), &ok);
        return ok;
    }
    return false;
}

const u64 kMaxU64 = 0xFFFFFFFFFFFFFFFFULL;

inline u64 age_of(u64 now, u64 then) { return now > then ? now - then : 0; }

} // namespace

// --------------------------------------------------------------------------- //
//  Coordinator
// --------------------------------------------------------------------------- //

Coordinator::Coordinator(RxVariant *rxzmr, RxVariant *rxepic, HashrateMeter *meter, Stats *stats,
                         int threads, int threads_recommended, int threads_requested,
                         bool affinity, const std::vector<int> &ordered_cpus, bool /*dual_mode*/)
    : rxzmr_(rxzmr),
      rxepic_(rxepic),
      meter_(meter),
      stats_(stats),
      threads_(std::max(1, threads)),
      threads_recommended_(std::max(0, threads_recommended)),
      threads_requested_(std::max(0, threads_requested)),
      affinity_(affinity),
      dual_(rxzmr_ != nullptr && rxepic_ != nullptr)
{
    if (affinity_) {
        if (!ordered_cpus.empty()) {
            // Ordre calcule par topology.cpp : threads recommandes d'abord (coeurs
            // physiques repartis sur les CCD), puis le reste (SMT).
            allowed_cpus_ = ordered_cpus;
        } else {
            cpu_set_t set;
            CPU_ZERO(&set);
            if (sched_getaffinity(0, sizeof(set), &set) == 0) {
                for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
                    if (CPU_ISSET(cpu, &set)) allowed_cpus_.push_back(cpu);
                }
            }
        }
        // Un thread par CPU logique au maximum, meme si -t demande davantage.
        if (static_cast<int>(allowed_cpus_.size()) < threads_ && !allowed_cpus_.empty()) {
            threads_ = static_cast<int>(allowed_cpus_.size());
        }
    }
}

Coordinator::~Coordinator()
{
    stop();
}

void Coordinator::start()
{
    if (running_.exchange(true)) return;
    workers_.reserve(static_cast<size_t>(threads_));
    for (int i = 0; i < threads_; ++i) {
        workers_.emplace_back(&Coordinator::worker_main, this, i);
    }
}

void Coordinator::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_.exchange(false)) return;
    }
    cv_.notify_all();
    queue_cv_.notify_all();
    for (auto &t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

void Coordinator::wait_for_change(int timeout_ms)
{
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms));
}

void Coordinator::set_share_notifier(std::function<void(Source)> cb)
{
    share_notifier_ = std::move(cb);
}

void Coordinator::set_donate_level(int level)
{
    std::lock_guard<std::mutex> lock(mutex_);
    ledger_ = DonateLedger(clamp_donate_level(level));
}

void Coordinator::set_dev_share_notifier(std::function<void(Source)> cb)
{
    dev_share_notifier_ = std::move(cb);
}

void Coordinator::set_dev_pool_up(Source src)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (src == Source::Epic) dev_epic_up_ = true;
    else if (src == Source::Zmr) dev_zmr_up_ = true;
    recompute_locked();
}

void Coordinator::set_dev_pool_down(Source src)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (src == Source::Epic) {
        dev_epic_up_ = false;
        dev_epic_job_.reset();
    } else if (src == Source::Zmr) {
        dev_zmr_up_ = false;
        dev_zmr_job_.reset();
    }
    recompute_locked();
}

void Coordinator::on_dev_epic_status(bool randomx, const std::shared_ptr<Job> &job, const std::string &algorithm,
                                     u64 height, u64 diff)
{
    (void)algorithm;
    (void)height;
    (void)diff;
    std::lock_guard<std::mutex> lock(mutex_);
    // Pas de request_seed ici : le pool de frais est le meme que le pool utilisateur
    // pour cette piece, la graine d'epoque est donc deja celle du moteur RandomX.
    const bool valid_job = randomx && job && job->diff > 0 && job->blob.size() >= 16 && !job->seed_hex.empty();
    if (valid_job) {
        std::shared_ptr<Job> j = job;
        j->dev = true;
        dev_epic_job_ = std::move(j);
    } else {
        dev_epic_job_.reset();
    }
    recompute_locked();
}

void Coordinator::on_dev_zmr_job(const std::shared_ptr<Job> &job)
{
    if (!job) return;
    std::lock_guard<std::mutex> lock(mutex_);
    std::shared_ptr<Job> j = job;
    j->dev = true;
    dev_zmr_job_ = std::move(j);
    recompute_locked();
}

std::shared_ptr<Job> Coordinator::dev_job_locked(Source &src) const
{
    src = Source::None;
    if (rxepic_ && dev_epic_up_ && dev_epic_job_) {
        src = Source::Epic;
        return dev_epic_job_;
    }
    if (rxzmr_ && dev_zmr_up_ && dev_zmr_job_) {
        src = Source::Zmr;
        return dev_zmr_job_;
    }
    return nullptr;
}

void Coordinator::set_pool_label(Source src, const std::string &label)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (src == Source::Epic) epic_label_ = label;
    else if (src == Source::Zmr) zmr_label_ = label;
}

void Coordinator::set_pool_up(Source src)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (src == Source::Epic) epic_up_ = true;
    else if (src == Source::Zmr) zmr_up_ = true;
    recompute_locked();
}

void Coordinator::set_pool_down(Source src)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (src == Source::Epic) {
        epic_up_ = false;
        epic_rx_ = false;
        epic_job_.reset();
    } else if (src == Source::Zmr) {
        zmr_up_ = false;
        zmr_job_.reset();
    }
    recompute_locked();
}

void Coordinator::on_epic_status(bool randomx, const std::shared_ptr<Job> &job, const std::string &algorithm,
                                 u64 height, u64 diff, const std::string &seed_hex)
{
    std::lock_guard<std::mutex> lock(mutex_);
    epic_height_ = height;
    epic_seen_ = true;
    if (!algorithm.empty()) epic_algo_ = algorithm;
    // Le dataset rx/epic est préparé (ou gardé chaud) pour la graine de l'époque courante,
    // même pendant un bloc non-RandomX : le tour RandomX suivant est immédiat.
    if (rxepic_ && !seed_hex.empty()) rxepic_->request_seed(seed_hex);

    const bool valid_job = randomx && job && job->diff > 0 && job->blob.size() >= 16 && !job->seed_hex.empty();
    if (valid_job) {
        epic_rx_ = true;
        epic_job_ = job;
        epic_diff_ = diff ? diff : job->diff;
    } else {
        epic_rx_ = false;
        epic_job_.reset();
        epic_diff_ = 0;
    }
    recompute_locked();
}

void Coordinator::on_zmr_job(const std::shared_ptr<Job> &job)
{
    if (!job) return;
    std::lock_guard<std::mutex> lock(mutex_);
    zmr_job_ = job;
    zmr_height_ = job->height;
    zmr_diff_ = job->diff;
    if (rxzmr_) rxzmr_->request_seed(job->seed_hex);
    recompute_locked();
}

void Coordinator::recompute_locked()
{
    std::shared_ptr<Job> next;
    Source ns = Source::None;
    if (donate_active_) {
        // Fenetre de frais : on mine un job de frais (EPIC RandomX prioritaire, sinon ZMR).
        next = dev_job_locked(ns);
    } else if (rxepic_ && epic_up_ && epic_rx_ && epic_job_) {
        next = epic_job_;
        ns = Source::Epic;
    } else if (rxzmr_ && zmr_up_ && zmr_job_) {
        next = zmr_job_;
        ns = Source::Zmr;
    }
    dispatch_locked(next, ns);
}

void Coordinator::dispatch_locked(const std::shared_ptr<Job> &job, Source source)
{
    if (job == current_ && source == current_source_) return;
    if (!job && !current_) return;

    const Source previous = current_source_;
    const bool prev_dev = current_ && current_->dev;
    const bool new_dev = job && job->dev;
    const u64 now_steady = steady_ms();
    // Comptabilise le temps passe sur la source precedente (statistiques de tours).
    // Les fenetres de frais ne comptent ni dans les tours ni dans le temps par piece.
    if (segment_start_ms_) {
        if (segment_source_ == Source::Epic) duty_epic_ms_ += now_steady - segment_start_ms_;
        else if (segment_source_ == Source::Zmr) duty_zmr_ms_ += now_steady - segment_start_ms_;
    }
    current_ = job;
    current_source_ = source;
    ++generation_counter_;
    active_generation_.store(generation_counter_);
    current_since_ms_ = now_steady;
    if (new_dev || !job) {
        segment_source_ = Source::None;
        segment_start_ms_ = 0;
    } else {
        segment_source_ = source;
        segment_start_ms_ = now_steady;
    }

    if (job && new_dev) {
        LOG_D("frais", "job de frais %s %s hauteur %llu diff %s (%s)", source_name(source), algo_name(job->algo),
              static_cast<unsigned long long>(job->height), format_diff(job->diff).c_str(), job->pool_label.c_str());
    } else if (job) {
        // Message explicite de bascule (EPIC <-> ZMR), en plus des lignes de tour
        // conservees pour FarmPilot. Rien n'est annonce entre un job utilisateur et un
        // job de frais : la reprise est journalisee par la fenetre de frais.
        if (!prev_dev) {
            if (source != previous) {
                ++switch_count_;
                last_switch_ms_ = now_steady;
            }
        } else if (source != previous) {
            LOG_I("frais", "reprise du minage utilisateur %s (%s), pool %s", source_name(source),
                  algo_name(job->algo), job->pool_label.c_str());
        }
        if (!prev_dev && source != previous) {
            const std::string from = previous == Source::None ? std::string("demarrage") : std::string(source_name(previous));
            std::string msg;
            if (source == Source::Epic) {
                msg = "bascule " + from + " -> EPIC : bloc RandomX hauteur " + std::to_string(job->height) +
                      ", rx/epic, diff " + format_diff(job->diff) + ", pool " + job->pool_label;
            } else {
                std::string why;
                if (previous == Source::None) why = "aucun job EPIC RandomX disponible";
                else if (!epic_up_) why = "pool EPIC indisponible";
                else if (epic_job_) why = "job EPIC non exploitable";
                else why = "bloc EPIC " + (epic_algo_.empty() ? std::string("non-RandomX") : epic_algo_) + " (non-RandomX)";
                msg = "bascule " + from + " -> ZMR (repli) : " + why + ", rx/zecnero2, diff " + format_diff(job->diff) +
                      ", pool " + job->pool_label;
            }
            LOG_I("cpu", "%s", msg.c_str());
        }

        bool turn_changed = false;
        bool epic_turn = false;
        if (source == Source::Epic && turn_state_ != 1) {
            turn_state_ = 1;
            turn_changed = true;
            epic_turn = true;
        } else if (source == Source::Zmr && turn_state_ != 0) {
            turn_state_ = 0;
            turn_changed = true;
            epic_turn = false;
        }
        // Les tours ne sont annonces qu'une fois le premier job EPIC connu : avant cela,
        // le repli ZMR n'est pas un tour "ProgPoW/Cuckoo" d'Epic Cash.
        if (turn_changed && rxepic_ != nullptr && epic_seen_) {
            std::string detail;
            if (epic_turn) {
                detail = "hauteur " + std::to_string(job->height) + ", rx/epic, diff " + format_diff(job->diff);
            } else if (!epic_up_) {
                detail = "EPIC indisponible, repli ZMR rx/zecnero2, diff " + format_diff(job->diff);
            } else {
                detail = "bloc EPIC " + (epic_algo_.empty() ? std::string("non-RandomX") : epic_algo_)
                       + ", repli ZMR rx/zecnero2, diff " + format_diff(job->diff);
            }
            Logger::get().turn(epic_turn, detail);
        }
        LOG_I("net", "new job from %s diff %s algo %s height %" PRIu64, job->pool_label.c_str(),
              format_diff(job->diff).c_str(), algo_name(job->algo), job->height);
    } else if (prev_dev) {
        LOG_D("frais", "aucun job de frais disponible pour l'instant");
    } else if (previous != Source::None) {
        LOG_I("cpu", "bascule %s -> arret du minage : aucun job disponible", source_name(previous));
    }
    cv_.notify_all();
}

void Coordinator::submit(Share &&share)
{
    const Source src = share.source;
    const bool dev = share.dev;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (dev) {
            if (!donate_active_) {
                LOG_D("frais", "partage de frais abandonné (fenetre terminee)");
                return;
            }
        } else if (src == Source::Epic) {
            if (!(epic_up_ && epic_rx_)) {
                LOG_D("cpu", "partage EPIC abandonné (pool EPIC indisponible ou bloc non-RandomX)");
                return;
            }
        } else if (src == Source::Zmr) {
            if (!(zmr_up_ && zmr_job_)) {
                LOG_D("cpu", "partage ZMR abandonné (pool ZMR indisponible)");
                return;
            }
        } else {
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (dev) {
            if (src == Source::Epic) dev_epic_queue_.push_back(std::move(share));
            else if (src == Source::Zmr) dev_zmr_queue_.push_back(std::move(share));
            else return;
        } else {
            if (src == Source::Epic) epic_queue_.push_back(std::move(share));
            else zmr_queue_.push_back(std::move(share));
        }
    }
    queue_cv_.notify_one();
    // Reveil immediat du thread reseau pour envoyer le partage sans attendre
    // le prochain cycle de lecture du pool.
    if (dev) {
        if (dev_share_notifier_) dev_share_notifier_(src);
    } else if (share_notifier_) {
        share_notifier_(src);
    }
}

bool Coordinator::try_pop_share(Source src, Share &out)
{
    std::lock_guard<std::mutex> lock(queue_mutex_);
    std::deque<Share> &q = (src == Source::Epic) ? epic_queue_ : zmr_queue_;
    if (q.empty()) return false;
    out = std::move(q.front());
    q.pop_front();
    return true;
}

void Coordinator::clear_shares(Source src)
{
    std::lock_guard<std::mutex> lock(queue_mutex_);
    if (src == Source::Epic) epic_queue_.clear();
    else zmr_queue_.clear();
}

bool Coordinator::try_pop_dev_share(Source src, Share &out)
{
    std::lock_guard<std::mutex> lock(queue_mutex_);
    std::deque<Share> &q = (src == Source::Epic) ? dev_epic_queue_ : dev_zmr_queue_;
    if (q.empty()) return false;
    out = std::move(q.front());
    q.pop_front();
    return true;
}

void Coordinator::clear_dev_shares(Source src)
{
    std::lock_guard<std::mutex> lock(queue_mutex_);
    if (src == Source::Epic) dev_epic_queue_.clear();
    else dev_zmr_queue_.clear();
}

void Coordinator::end_donate_window_locked(const char *reason)
{
    donate_active_ = false;
    donate_stall_since_ms_ = 0;
    const u64 paid_in_window = donate_window_dev_ms_;
    donate_window_dev_ms_ = 0;
    LOG_I("frais", "fin de la fenetre de frais (%s) : %llu s payees, dette restante %llu s",
          reason, static_cast<unsigned long long>(paid_in_window / 1000),
          static_cast<unsigned long long>(ledger_.debt_ms() / 1000));
    {
        std::lock_guard<std::mutex> qlock(queue_mutex_);
        dev_epic_queue_.clear();
        dev_zmr_queue_.clear();
    }
    // Reprend immediatement le job utilisateur en cours.
    recompute_locked();
}

void Coordinator::donate_tick()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const u64 now = steady_ms();
    if (!donate_last_tick_ms_) {
        donate_last_tick_ms_ = now;
        return;
    }
    const u64 dt = now > donate_last_tick_ms_ ? now - donate_last_tick_ms_ : 0;
    donate_last_tick_ms_ = now;
    if (dt == 0) return;

    const bool dev_mining = current_ && current_->dev;

    if (donate_active_) {
        if (dev_mining) {
            ledger_.add_dev_time(dt);
            donate_window_dev_ms_ += dt;
            if (ledger_.debt_ms() == 0) {
                end_donate_window_locked("dette payee");
            } else if (donate_window_dev_ms_ >= kDonateMaxWindowMs) {
                end_donate_window_locked("duree maximale de fenetre atteinte");
            }
        } else if (ledger_.debt_ms() == 0) {
            end_donate_window_locked("dette payee");
        } else if (!donate_stall_since_ms_) {
            // Fenetre ouverte mais aucun job de frais disponible : on ne facture pas
            // ce temps, on attend un peu puis on rend la main a l'utilisateur.
            donate_stall_since_ms_ = now;
        } else if (now - donate_stall_since_ms_ >= kDonateStallTimeoutMs) {
            end_donate_window_locked("aucun job de frais disponible");
        }
        return;
    }

    // Mode utilisateur : le temps de minage effectif credite la dette de frais.
    if (current_) ledger_.add_user_time(dt);
    if (!ledger_.due()) return;
    Source src = Source::None;
    const std::shared_ptr<Job> job = dev_job_locked(src);
    if (!job) return; // pool de frais pas encore pret : la dette continue de s'accumuler (plafonnee)
    donate_active_ = true;
    donate_stall_since_ms_ = 0;
    donate_window_dev_ms_ = 0;
    ledger_.note_window();
    LOG_I("frais", "debut de la fenetre de frais de developpement (%d %%) : %s %s, dette %llu s",
          ledger_.level(), source_name(src), algo_name(job->algo),
          static_cast<unsigned long long>(ledger_.debt_ms() / 1000));
    recompute_locked();
}

Coordinator::Status Coordinator::status() const
{
    Status st;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st.dual = dual_;
        st.epic_configured = rxepic_ != nullptr;
        st.zmr_configured = rxzmr_ != nullptr;
        st.epic_up = epic_up_;
        st.zmr_up = zmr_up_;
        st.epic_rx = epic_rx_;
        st.epic_label = epic_label_;
        st.zmr_label = zmr_label_;
        st.epic_algo = epic_algo_;
        st.active = current_source_;
        st.active_generation = active_generation_.load();
        st.switch_count = switch_count_;
        if (current_source_ == Source::None) st.last_switch_age_ms = 0;
        else st.last_switch_age_ms = last_switch_ms_ ? age_of(steady_ms(), last_switch_ms_) : 0;
        st.epic_ms = duty_epic_ms_;
        st.zmr_ms = duty_zmr_ms_;
        if (segment_start_ms_ && segment_source_ == Source::Epic) st.epic_ms += age_of(steady_ms(), segment_start_ms_);
        if (segment_start_ms_ && segment_source_ == Source::Zmr) st.zmr_ms += age_of(steady_ms(), segment_start_ms_);
        st.job_age_ms = current_since_ms_ ? (steady_ms() > current_since_ms_ ? steady_ms() - current_since_ms_ : 0) : 0;
        if (current_) {
            st.active_job_id = current_->id;
            st.active_pool = current_->pool_label;
            st.active_algo = algo_name(current_->algo);
            st.active_height = current_->height;
            st.active_diff = current_->diff;
        } else {
            // aucun job actif : on annonce tout de meme le pool principal
            st.active_pool = !epic_label_.empty() ? epic_label_ : zmr_label_;
        }
        st.epic_height = epic_height_;
        st.epic_diff = epic_diff_;
        st.zmr_height = zmr_height_;
        st.zmr_diff = zmr_diff_;
        st.threads = threads_;
        st.threads_recommended = threads_recommended_;
        st.threads_requested = threads_requested_;
        st.active_dev = current_ && current_->dev;
        st.donate_level = ledger_.level();
        st.donate_active = donate_active_;
        st.donate_debt_ms = ledger_.debt_ms();
        st.donate_paid_ms = ledger_.paid_ms();
        st.donate_user_ms = ledger_.user_ms();
        st.donate_windows = ledger_.windows();
        st.donate_source = (donate_active_ && current_ && current_->dev) ? current_source_ : Source::None;
        st.dev_epic_up = dev_epic_up_;
        st.dev_zmr_up = dev_zmr_up_;
    }
    if (dev_stats_) {
        st.donate_ok = dev_stats_->accepted();
        st.donate_ko = dev_stats_->rejected();
    }
    if (rxepic_) {
        st.epic_loaded = true;
        st.epic_full_mem = rxepic_->full_mem();
        st.epic_huge = rxepic_->cache_huge() && rxepic_->dataset_huge();
        st.epic_seed = rxepic_->current_seed();
        st.epic_ready = rxepic_->is_ready();
        st.epic_initializing = rxepic_->initializing();
    }
    if (rxzmr_) {
        st.zmr_loaded = true;
        st.zmr_full_mem = rxzmr_->full_mem();
        st.zmr_huge = rxzmr_->cache_huge() && rxzmr_->dataset_huge();
        st.zmr_seed = rxzmr_->current_seed();
        st.zmr_ready = rxzmr_->is_ready();
        st.zmr_initializing = rxzmr_->initializing();
    }
    return st;
}

void Coordinator::worker_main(int index)
{
    if (affinity_ && !allowed_cpus_.empty()) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(allowed_cpus_[static_cast<size_t>(index) % allowed_cpus_.size()], &set);
        pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    }

    randomx_vm *vm_epic = nullptr;
    randomx_vm *vm_zmr = nullptr;
    u64 seen_gen = 0;
    std::vector<u8> buf_a, buf_b;

    while (running_.load()) {
        std::shared_ptr<Job> job;
        u64 gen = 0;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] {
                return !running_.load() ||
                       (current_ && active_generation_.load(std::memory_order_acquire) != seen_gen);
            });
            if (!running_.load()) break;
            job = current_;
            gen = active_generation_.load(std::memory_order_acquire);
            seen_gen = gen;
        }

        if (!job) continue;
        const bool epic = (job->algo == Algo::RxEpic);
        RxVariant *variant = epic ? rxepic_ : rxzmr_;
        if (!variant) {
            seen_gen = 0; // pas de variante pour cet algorithme : on re-verifiera au prochain job
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }

        RxAccess access;
        auto still_wanted = [&] {
            return running_.load() && active_generation_.load(std::memory_order_acquire) == gen;
        };
        if (!variant->acquire(job->seed_hex, still_wanted, access)) continue;

        randomx_vm *&slot = epic ? vm_epic : vm_zmr;
        if (!slot) {
            slot = variant->create_vm();
            if (!slot) {
                LOG_E("cpu", "thread %d : création de la VM RandomX %s impossible (nouvel essai)", index, variant->label().c_str());
                access.reset();
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                seen_gen = 0; // force une nouvelle tentative sur le meme job
                continue;
            }
        }
        randomx_vm *vm = slot;
        const RxApi &api = variant->api();

        const size_t size = job->blob.size();
        const size_t off = job->nonce_offset;
        if (off + 4 > size) {
            access.reset();
            seen_gen = 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        buf_a.assign(job->blob.begin(), job->blob.end());
        buf_b.assign(job->blob.begin(), job->blob.end());

        // Chaque thread reserve les nonces par blocs de 64 : un seul acces atomique
        // par bloc au lieu d'un par hash (moins de contention sur la ligne de cache).
        constexpr u32 kNonceChunk = 64;
        u32 chunk_base = job->nonce.fetch_add(kNonceChunk, std::memory_order_relaxed);
        u32 chunk_off = 0;
        u32 nonce = chunk_base;
        write_le32(buf_a.data() + off, nonce);
        api.hash_first(vm, buf_a.data(), size);

        u8 hash[32];
        const u64 target = job->target;
        for (;;) {
            if (!running_.load(std::memory_order_relaxed) ||
                active_generation_.load(std::memory_order_acquire) != gen) {
                break;
            }
            ++chunk_off;
            if (chunk_off >= kNonceChunk) {
                chunk_base = job->nonce.fetch_add(kNonceChunk, std::memory_order_relaxed);
                chunk_off = 0;
            }
            const u32 next_nonce = chunk_base + chunk_off;
            write_le32(buf_b.data() + off, next_nonce);
            api.hash_next(vm, buf_b.data(), size, hash);
            meter_->add(1);

            // RandomX v2 (Zecnero) : le hash rendu par hash_next est celui de buf_a
            // (le nonce `nonce`). La valeur comparee a la cible est le commitment
            // Blake2b-256(buf_a || hash) ; le hash v2 brut est joint au partage.
            u8 commitment[32] = {};
            const u8 *compared = hash;
            u64 value = 0;
            if (epic) {
                value = epic_hash_value(hash);
            } else {
                if (!api.commitment) {
                    LOG_E("cpu", "thread %d : randomx_calculate_commitment absent de la bibliotheque ZMR", index);
                    break;
                }
                api.commitment(buf_a.data(), size, hash, commitment);
                compared = commitment;
                value = zmr_hash_value(commitment);
            }
            if (target != 0 && value < target) {
                Share share;
                share.source = epic ? Source::Epic : Source::Zmr;
                share.dev = job->dev;
                share.job_id = job->id;
                share.height = job->height;
                share.epic_job_id = job->epic_job_id;
                share.nonce = nonce;
                share.epic_nonce_high = job->epic_nonce_high;
                std::memcpy(share.hash.data(), compared, 32);
                if (!epic) std::memcpy(share.v2_hash.data(), hash, 32);
                share.diff = value ? (kMaxU64 / value) : 0;
                if (share.diff == 0) share.diff = job->diff;
                share.job_generation = gen;
                share.found_ms = now_ms();
                submit(std::move(share));
            }
            buf_a.swap(buf_b);
            nonce = next_nonce;
        }
        access.reset();
    }

    // Les VM sont détruites avant la fin du Coordinateur (donc avant les variantes).
    if (vm_epic && rxepic_) rxepic_->destroy_vm(vm_epic);
    if (vm_zmr && rxzmr_) rxzmr_->destroy_vm(vm_zmr);
}

// --------------------------------------------------------------------------- //
//  PoolClient
// --------------------------------------------------------------------------- //

bool parse_zmr_target(const std::string &target_hex, u64 &target, u64 &diff)
{
    target = 0;
    diff = 0;
    std::vector<u8> raw;
    if (!from_hex(target_hex, raw)) return false;
    if (raw.size() == 4) {
        const u32 raw32 = static_cast<u32>(raw[0]) | (static_cast<u32>(raw[1]) << 8) |
                          (static_cast<u32>(raw[2]) << 16) | (static_cast<u32>(raw[3]) << 24);
        if (raw32 == 0) return false;
        target = kMaxU64 / (0xFFFFFFFFULL / raw32);
    } else if (raw.size() == 8) {
        for (int i = 0; i < 8; ++i) target |= static_cast<u64>(raw[static_cast<size_t>(i)]) << (8 * i);
    } else {
        return false;
    }
    if (target == 0) return false;
    diff = kMaxU64 / target;
    return true;
}

PoolClient::PoolClient(PoolConfig cfg, Coordinator *coord, Stats *stats, bool dev)
    : cfg_(std::move(cfg)),
      coord_(coord),
      stats_(stats),
      dev_(dev),
      log_label_(dev ? cfg_.label() + " [frais]" : cfg_.label()),
      epic_nonce_high_(rand_u32())
{
    if (::pipe2(wake_pipe_, O_NONBLOCK | O_CLOEXEC) != 0) {
        wake_pipe_[0] = wake_pipe_[1] = -1;
    }
}

PoolClient::~PoolClient()
{
    stop();
    join();
    if (wake_pipe_[0] >= 0) ::close(wake_pipe_[0]);
    if (wake_pipe_[1] >= 0) ::close(wake_pipe_[1]);
    wake_pipe_[0] = wake_pipe_[1] = -1;
}

void PoolClient::wake()
{
    if (wake_pipe_[1] >= 0) {
        const char b = 1;
        const ssize_t r = ::write(wake_pipe_[1], &b, 1);
        (void)r; // un octet suffit ; si le tube est plein, un reveil est deja en attente
    }
}

void PoolClient::start()
{
    if (thread_.joinable()) return;
    stop_ = false;
    thread_ = std::thread(&PoolClient::run, this);
}

void PoolClient::stop()
{
    stop_ = true;
}

void PoolClient::join()
{
    if (thread_.joinable()) thread_.join();
}

bool PoolClient::interruptible_sleep(int ms)
{
    const u64 end = steady_ms() + static_cast<u64>(std::max(0, ms));
    while (!stop_.load()) {
        const u64 now = steady_ms();
        if (now >= end) return true;
        const u64 remain = end - now;
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min<u64>(50, remain)));
    }
    return false;
}

void PoolClient::run()
{
    if (!dev_) coord_->set_pool_label(cfg_.source, cfg_.label());
    u64 backoff = 1000;

    while (!stop_.load()) {
        if (!dev_) coord_->set_pool_label(cfg_.source, cfg_.label());
        LOG_I("net", "%s : connexion à %s:%d%s (%s)…", log_label_.c_str(), cfg_.host.c_str(), cfg_.port,
              cfg_.tls ? " [TLS]" : "", algo_name(cfg_.algo));

        std::string err;
        if (!stream_.connect(cfg_.host, cfg_.port, cfg_.tls, 10000, err, cfg_.tls_fingerprint)) {
            if (stop_.load()) break;
            if (dev_) coord_->set_dev_pool_down(cfg_.source);
            else coord_->set_pool_down(cfg_.source);
            LOG_W("net", "%s : %s (nouvelle tentative dans %llu s)", log_label_.c_str(), err.c_str(),
                  static_cast<unsigned long long>(backoff / 1000));
            if (!interruptible_sleep(static_cast<int>(backoff))) break;
            backoff = std::min<u64>(backoff * 2, 30000);
            continue;
        }
        backoff = 1000;

        line_buf_.clear();
        last_epic_key_.clear();
        last_zmr_key_.clear();
        pending_.clear();
        rpc_id_.clear();
        logged_in_ = false;
        keepalive_ = false;
        want_close_ = false;
        next_seq_ = 2; // l'id 1 est réservé au login ZMR
        connect_ms_ = steady_ms();
        last_recv_ms_ = connect_ms_;
        last_keepalive_ms_ = connect_ms_;

        if (cfg_.source == Source::Epic) send_epic_login();
        else send_zmr_login();

        while (!stop_.load() && !want_close_) {
            // Attente : donnees du pool (socket) OU partage a envoyer (tube interne).
            // Le reveil par tube permet de soumettre un partage en quelques microsecondes
            // au lieu d'attendre la fin du delai de lecture (jusqu'a 200 ms avant la 1.0.2).
            bool readable = stream_.fd() >= 0 && stream_.pending() > 0;
            if (!readable) {
                pollfd pfds[2];
                int nfds = 0;
                int idx_sock = -1, idx_wake = -1;
                if (stream_.fd() >= 0) {
                    idx_sock = nfds;
                    pfds[nfds].fd = stream_.fd();
                    pfds[nfds].events = POLLIN;
                    pfds[nfds].revents = 0;
                    ++nfds;
                }
                if (wake_pipe_[0] >= 0) {
                    idx_wake = nfds;
                    pfds[nfds].fd = wake_pipe_[0];
                    pfds[nfds].events = POLLIN;
                    pfds[nfds].revents = 0;
                    ++nfds;
                }
                if (nfds == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                } else {
                    const int prc = ::poll(pfds, static_cast<nfds_t>(nfds), 100);
                    if (prc > 0) {
                        if (idx_sock >= 0 && (pfds[idx_sock].revents & (POLLIN | POLLHUP | POLLERR))) readable = true;
                        if (idx_wake >= 0 && (pfds[idx_wake].revents & POLLIN)) {
                            char drain[64];
                            while (::read(wake_pipe_[0], drain, sizeof(drain)) > 0) {}
                        }
                    }
                }
            }
            if (readable) {
                u8 buf[16384];
                std::string rerr;
                const ssize_t n = stream_.read_some(buf, sizeof(buf), rerr);
                if (n < 0) {
                    if (!stop_.load()) LOG_W("net", "%s : %s", log_label_.c_str(), rerr.c_str());
                    break;
                }
                if (n > 0) {
                    last_recv_ms_ = steady_ms();
                    line_buf_.append(reinterpret_cast<const char *>(buf), static_cast<size_t>(n));
                    if (line_buf_.size() > (4u << 20)) {
                        LOG_W("net", "%s : message du pool trop volumineux, reconnexion", log_label_.c_str());
                        break;
                    }
                    process_buffer();
                }
            }
            if (logged_in_) drain_submits();

            const u64 now = steady_ms();
            if (cfg_.source == Source::Zmr && logged_in_ && keepalive_ && now - last_keepalive_ms_ >= 30000) {
                last_keepalive_ms_ = now;
                Json params = Json::object();
                params.set("id", Json::string(rpc_id_));
                Json doc = Json::object();
                doc.set("id", Json::number(next_seq()));
                doc.set("jsonrpc", Json::string("2.0"));
                doc.set("method", Json::string("keepalived"));
                doc.set("params", std::move(params));
                send_json(doc);
            }
            // Liaison muette : le pool EPIC pousse un job toutes les ~15 s et le pool ZMR
            // toutes les ~30 s a 1 min. Sans aucune donnee pendant le delai ci-dessous, la
            // connexion TCP est probablement morte (coupure reseau silencieuse) : on
            // reconnecte pour reprendre les jobs au lieu de rester bloque sur le repli.
            const u64 idle_ms = now > last_recv_ms_ ? now - last_recv_ms_ : 0;
            const u64 idle_limit = (cfg_.source == Source::Epic) ? 50000ULL : 240000ULL;
            if (logged_in_ && idle_ms > idle_limit) {
                LOG_W("net", "%s : aucune donnée reçue depuis %llu s (liaison muette), reconnexion", log_label_.c_str(),
                      static_cast<unsigned long long>(idle_ms / 1000));
                break;
            }
        }

        stream_.close();
        logged_in_ = false;
        fail_all_pending("connexion perdue");
        // A l'arret du mineur, on ne signale pas une "deconnexion" au coordinateur :
        // cela declencherait un dernier changement de job et un tour de repli fictifs.
        if (stop_.load()) break;
        if (dev_) {
            coord_->set_dev_pool_down(cfg_.source);
            coord_->clear_dev_shares(cfg_.source);
        } else {
            coord_->set_pool_down(cfg_.source);
            coord_->clear_shares(cfg_.source);
        }

        LOG_W("net", "%s : déconnecté, nouvelle tentative dans %llu s", log_label_.c_str(),
              static_cast<unsigned long long>(backoff / 1000));
        if (!interruptible_sleep(static_cast<int>(backoff))) break;
        backoff = std::min<u64>(backoff * 2, 30000);
    }
}

void PoolClient::process_buffer()
{
    for (;;) {
        const size_t pos = line_buf_.find('\n');
        if (pos == std::string::npos) break;
        std::string line = line_buf_.substr(0, pos);
        line_buf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (!t.empty()) handle_line(t);
    }
}

void PoolClient::handle_line(const std::string &line)
{
    Json doc;
    std::string err;
    if (!Json::parse(line, doc, &err) || !doc.is_object()) {
        LOG_D("net", "%s : message ignoré (JSON invalide : %s) : %.160s", log_label_.c_str(), err.c_str(), line.c_str());
        return;
    }
    if (cfg_.source == Source::Epic) handle_epic(doc);
    else handle_zmr(doc);
}

bool PoolClient::send_json(const Json &doc)
{
    std::string line = doc.dump();
    line.push_back('\n');
    std::string err;
    if (!stream_.write_all(line.data(), line.size(), 5000, err)) {
        LOG_W("net", "%s : envoi impossible : %s", log_label_.c_str(), err.c_str());
        want_close_ = true;
        return false;
    }
    LOG_D("net", "-> %s %.400s", log_label_.c_str(), line.c_str());
    return true;
}

void PoolClient::send_epic_login()
{
    Json params = Json::object();
    params.set("login", Json::string(cfg_.user));
    params.set("pass", Json::string(cfg_.pass));
    params.set("agent", Json::string(EPZMINER_UA));
    Json doc = Json::object();
    doc.set("id", Json::string("login"));
    doc.set("jsonrpc", Json::string("2.0"));
    doc.set("method", Json::string("login"));
    doc.set("params", std::move(params));
    send_json(doc);
}

void PoolClient::send_zmr_login()
{
    Json params = Json::object();
    params.set("login", Json::string(cfg_.user));
    params.set("pass", Json::string(cfg_.pass));
    params.set("agent", Json::string(EPZMINER_UA));
    if (!cfg_.rig_id.empty()) params.set("rigid", Json::string(cfg_.rig_id));
    // Liste des algorithmes gérés (convention XMRig) : le pool Zecnero y reconnait
    // un mineur qui sait miner rx/zecnero2 et renvoie le champ "algo" dans ses jobs.
    Json algos = Json::array();
    algos.push(Json::string("rx/zecnero2"));
    params.set("algo", std::move(algos));
    Json doc = Json::object();
    doc.set("id", Json::number(static_cast<int64_t>(1)));
    doc.set("jsonrpc", Json::string("2.0"));
    doc.set("method", Json::string("login"));
    doc.set("params", std::move(params));
    send_json(doc);
}

void PoolClient::drain_submits()
{
    Share share;
    while (dev_ ? coord_->try_pop_dev_share(cfg_.source, share) : coord_->try_pop_share(cfg_.source, share)) {
        if (!logged_in_ || !stream_.is_open()) {
            stats_->record_lost(cfg_.source, share.diff, 0, "pool non connecté");
            continue;
        }
        if (cfg_.source == Source::Epic) send_epic_submit(share);
        else send_zmr_submit(share);
    }
}

void PoolClient::send_epic_submit(const Share &share)
{
    const u64 seq = next_seq();
    const u64 nonce = (static_cast<u64>(share.epic_nonce_high) << 32) | swap32(share.nonce);

    Json hash = Json::array();
    for (size_t i = 0; i < 32; ++i) hash.push(Json::number(static_cast<uint64_t>(share.hash[i])));
    Json pow = Json::object();
    pow.set("RandomX", std::move(hash));

    Json params = Json::object();
    params.set("height", Json::number(share.height));
    params.set("job_id", Json::number(share.epic_job_id));
    params.set("nonce", Json::number(nonce));
    params.set("pow", std::move(pow));

    Json doc = Json::object();
    doc.set("id", Json::string(std::to_string(seq)));
    doc.set("jsonrpc", Json::string("2.0"));
    doc.set("method", Json::string("submit"));
    doc.set("params", std::move(params));

    if (!send_json(doc)) {
        stats_->record_lost(Source::Epic, share.diff, 0, "envoi impossible");
        return;
    }
    Pending p;
    p.source = Source::Epic;
    p.diff = share.diff;
    p.sent_ms = share.found_ms ? share.found_ms : now_ms();
    p.job_id = share.job_id;
    pending_[seq] = p;
}

void PoolClient::send_zmr_submit(const Share &share)
{
    const u64 seq = next_seq();
    u8 nonce_bytes[4];
    write_le32(nonce_bytes, share.nonce);

    Json params = Json::object();
    params.set("id", Json::string(rpc_id_));
    params.set("job_id", Json::string(share.job_id));
    params.set("nonce", Json::string(to_hex(nonce_bytes, sizeof(nonce_bytes))));
    // rx/zecnero2 : result = commitment (valeur comparee a la cible), commitment =
    // hash RandomX v2 brut, algo = algorithme du job (contrat Zecnero / XMRig).
    params.set("result", Json::string(to_hex(share.hash.data(), share.hash.size())));
    params.set("commitment", Json::string(to_hex(share.v2_hash.data(), share.v2_hash.size())));
    params.set("algo", Json::string("rx/zecnero2"));

    Json doc = Json::object();
    doc.set("id", Json::number(seq));
    doc.set("jsonrpc", Json::string("2.0"));
    doc.set("method", Json::string("submit"));
    doc.set("params", std::move(params));

    if (!send_json(doc)) {
        stats_->record_lost(Source::Zmr, share.diff, 0, "envoi impossible");
        return;
    }
    Pending p;
    p.source = Source::Zmr;
    p.diff = share.diff;
    p.sent_ms = share.found_ms ? share.found_ms : now_ms();
    p.job_id = share.job_id;
    pending_[seq] = p;
}

void PoolClient::finish_pending(u64 seq, bool accepted, const std::string &error)
{
    auto it = pending_.find(seq);
    if (it == pending_.end()) {
        LOG_D("net", "%s : réponse pour une requête inconnue (id %llu)", log_label_.c_str(),
              static_cast<unsigned long long>(seq));
        return;
    }
    const Pending p = it->second;
    pending_.erase(it);
    // p.sent_ms est l'horodatage epoch (now_ms) de la decouverte du partage.
    const u64 now = now_ms();
    const u64 latency = now > p.sent_ms ? now - p.sent_ms : 0;
    if (accepted) stats_->record_accepted(p.source, p.diff, latency);
    else stats_->record_rejected(p.source, p.diff, latency, error.empty() ? "rejeté par le pool" : error);
}

void PoolClient::fail_all_pending(const std::string &reason)
{
    const u64 now = now_ms();
    for (auto &kv : pending_) {
        const Pending &p = kv.second;
        const u64 latency = now > p.sent_ms ? now - p.sent_ms : 0;
        stats_->record_lost(p.source, p.diff, latency, reason);
    }
    pending_.clear();
}

void PoolClient::handle_epic(const Json &doc)
{
    const std::string method = json_method(doc);
    const std::string err = json_error_text(doc);
    const Json *jid = doc.find("id");

    if (method == "job") {
        parse_epic_job(doc.find("params"));
        return;
    }

    bool is_login = (method == "login");
    if (!is_login && jid && jid->is_string() && jid->string_value() == "login") is_login = true;
    if (is_login) {
        if (!err.empty()) {
            LOG_E("net", "%s : login EPIC refusé : %s", log_label_.c_str(), err.c_str());
            want_close_ = true;
            return;
        }
        if (logged_in_) return;
        logged_in_ = true;
        LOG_I("net", "%s : connecté (login EPIC OK)", log_label_.c_str());
        if (dev_) coord_->set_dev_pool_up(Source::Epic);
        else coord_->set_pool_up(Source::Epic);
        return;
    }

    u64 seq = 0;
    if (json_id_u64(jid, seq) && (method == "submit" || method == "result" || method.empty())) {
        finish_pending(seq, err.empty(), err);
        return;
    }
    if (!err.empty()) LOG_E("net", "%s : erreur du pool : %s", log_label_.c_str(), err.c_str());
}

void PoolClient::handle_zmr(const Json &doc)
{
    const std::string method = json_method(doc);
    const std::string err = json_error_text(doc);
    const Json *jid = doc.find("id");

    if (method == "job") {
        parse_zmr_job(doc.find("params"));
        return;
    }
    if (method == "mining.set_algo") {
        const Json *params = doc.find("params");
        if (params && params->is_array() && !params->array_items().empty() && params->array_items()[0].is_string()) {
            LOG_I("net", "%s : le pool demande l'algorithme %s", log_label_.c_str(), params->array_items()[0].string_value().c_str());
        }
        return;
    }
    if (method == "keepalived") return;

    u64 id = 0;
    if (!json_id_u64(jid, id)) {
        if (!err.empty()) LOG_E("net", "%s : erreur du pool : %s", log_label_.c_str(), err.c_str());
        return;
    }

    if (id == 1) {
        if (!err.empty()) {
            LOG_E("net", "%s : login ZMR refusé : %s", log_label_.c_str(), err.c_str());
            want_close_ = true;
            return;
        }
        const Json *result = doc.find("result");
        if (!result || !result->is_object()) {
            LOG_E("net", "%s : réponse de login ZMR invalide", log_label_.c_str());
            want_close_ = true;
            return;
        }
        const Json *rid = result->find("id");
        if (!rid || !rid->is_string() || rid->string_value().empty()) {
            LOG_E("net", "%s : login ZMR sans identifiant de session", log_label_.c_str());
            want_close_ = true;
            return;
        }
        rpc_id_ = rid->string_value();
        keepalive_ = false;
        const Json *ext = result->find("extensions");
        if (ext && ext->is_array()) {
            for (const auto &e : ext->array_items()) {
                if (e.is_string() && e.string_value() == "keepalive") keepalive_ = true;
            }
        }
        logged_in_ = true;
        LOG_I("net", "%s : connecté (login ZMR OK, session %s)", log_label_.c_str(), rpc_id_.c_str());
        if (dev_) coord_->set_dev_pool_up(Source::Zmr);
        else coord_->set_pool_up(Source::Zmr);
        const Json *job = result->find("job");
        if (job && job->is_object()) parse_zmr_job(job);
        return;
    }

    if (pending_.find(id) != pending_.end()) {
        finish_pending(id, err.empty(), err);
        return;
    }
    if (!err.empty()) {
        LOG_E("net", "%s : erreur du pool (id %llu) : %s", log_label_.c_str(),
              static_cast<unsigned long long>(id), err.c_str());
    }
}


} // namespace epz
