#include "core.h"
#include "log.h"

#include <algorithm>
#include <cinttypes>

namespace epz {

void HashrateMeter::sample()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const u64 now = steady_ms();
    const u64 total = total_.load(std::memory_order_relaxed);

    // Au plus un échantillon par seconde (l'appelant peut appeler plus souvent).
    if (!samples_.empty() && now > samples_.back().ms && now - samples_.back().ms < 950) {
        return;
    }
    samples_.push_back({now, total});

    // On garde un échantillon antérieur à la fenêtre de 15 min pour un calcul exact.
    while (samples_.size() > 2 && now > samples_[1].ms && now - samples_[1].ms > 905000) {
        samples_.pop_front();
    }

    auto rate = [&](u64 window_ms) -> double {
        if (samples_.size() < 2) return 0.0;
        const u64 target = now > window_ms ? now - window_ms : 0;
        // Premier échantillon dont l'horodatage est >= target.
        size_t i = 0;
        while (i + 1 < samples_.size() && samples_[i].ms < target) ++i;
        // On prend l'échantillon juste avant (ou égal) pour couvrir exactement la fenêtre.
        if (i > 0) --i;
        const Sample &ref = samples_[i];
        const u64 dt = now > ref.ms ? now - ref.ms : 0;
        if (dt == 0) return 0.0;
        const u64 dh = total > ref.total ? total - ref.total : 0;
        return static_cast<double>(dh) * 1000.0 / static_cast<double>(dt);
    };

    r10_ = rate(10000);
    r60_ = rate(60000);
    r900_ = rate(900000);
    if (r10_ > max10_) max10_ = r10_;
}

void HashrateMeter::get(double &r10, double &r60, double &r900, double &max10, u64 &total) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    r10 = r10_;
    r60 = r60_;
    r900 = r900_;
    max10 = max10_;
    total = total_.load(std::memory_order_relaxed);
}

void Stats::record_accepted(Source src, u64 diff, u64 latency_ms)
{
    const u64 ok = accepted_.fetch_add(1, std::memory_order_relaxed) + 1;
    const u64 ko = rejected_.load(std::memory_order_relaxed);
    if (src == Source::Epic) epic_ok_.fetch_add(1, std::memory_order_relaxed);
    else if (src == Source::Zmr) zmr_ok_.fetch_add(1, std::memory_order_relaxed);
    last_diff_.store(diff, std::memory_order_relaxed);
    last_latency_ms_.store(latency_ms, std::memory_order_relaxed);
    last_accepted_ms_.store(now_ms(), std::memory_order_relaxed);

    LOG_I(log_tag_, "accepted (%" PRIu64 "/%" PRIu64 ") diff %s (%" PRIu64 " ms) [%s]",
          ok, ko, format_diff(diff).c_str(), latency_ms, source_name(src));
}

void Stats::record_rejected(Source src, u64 diff, u64 latency_ms, const std::string &reason)
{
    const u64 ok = accepted_.load(std::memory_order_relaxed);
    const u64 ko = rejected_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (src == Source::Epic) epic_ko_.fetch_add(1, std::memory_order_relaxed);
    else if (src == Source::Zmr) zmr_ko_.fetch_add(1, std::memory_order_relaxed);
    last_diff_.store(diff, std::memory_order_relaxed);
    last_latency_ms_.store(latency_ms, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(error_mutex_);
        last_error_ = reason;
    }

    LOG_W(log_tag_, "rejected (%" PRIu64 "/%" PRIu64 ") diff %s (%" PRIu64 " ms) \"%s\" [%s]",
          ok, ko, format_diff(diff).c_str(), latency_ms, reason.c_str(), source_name(src));
}

void Stats::record_lost(Source src, u64 diff, u64 latency_ms, const std::string &reason)
{
    // Partage non confirmé (connexion perdue avant la réponse) : compté comme non accepté
    // dans les totaux, mais journalisé distinctement pour ne pas ressembler à un rejet du pool.
    const u64 ok = accepted_.load(std::memory_order_relaxed);
    const u64 ko = rejected_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (src == Source::Epic) epic_ko_.fetch_add(1, std::memory_order_relaxed);
    else if (src == Source::Zmr) zmr_ko_.fetch_add(1, std::memory_order_relaxed);
    last_diff_.store(diff, std::memory_order_relaxed);
    last_latency_ms_.store(latency_ms, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(error_mutex_);
        last_error_ = reason;
    }
    LOG_W(log_tag_, "lost (%" PRIu64 "/%" PRIu64 ") diff %s (%" PRIu64 " ms) \"%s\" [%s]",
          ok, ko, format_diff(diff).c_str(), latency_ms, reason.c_str(), source_name(src));
}

std::string Stats::last_error() const
{
    std::lock_guard<std::mutex> lock(error_mutex_);
    return last_error_;
}

} // namespace epz
