#include "donate.h"

#include <algorithm>

namespace epz {

const char *const kDevEpicWallet =
    "esZPrcqMTYSzbNiWZBX6y5jtLChE4Au8kUmiphgFi398UbP81Lym@epicbox.stackwallet.com";
const char *const kDevZmrWallet =
    "nu1znk0r67cdn6av35nnn5nefftcama2dtexmexcr8e8nfuvlq72rrjg8vs83mml9smfyxq04kxyagm02d0859d74c5hput4643uys4u9d7";

const char *dev_wallet_for(Source src)
{
    switch (src) {
    case Source::Epic: return kDevEpicWallet;
    case Source::Zmr:  return kDevZmrWallet;
    default:           return nullptr;
    }
}

int clamp_donate_level(int level)
{
    if (level < kDonateMinLevel) return kDonateMinLevel;
    if (level > kDonateMaxLevel) return kDonateMaxLevel;
    return level;
}

DonateLedger::DonateLedger(int level_percent)
    : level_(clamp_donate_level(level_percent))
{
}

void DonateLedger::add_user_time(u64 ms)
{
    if (ms == 0) return;
    user_ms_ += ms;
    const u64 denom = static_cast<u64>(100 - level_);
    const unsigned __int128 num = static_cast<unsigned __int128>(ms) * static_cast<unsigned>(level_) + accrue_rem_;
    const u64 add = static_cast<u64>(num / denom);
    accrue_rem_ = static_cast<u64>(num % denom);
    if (debt_ms_ >= kDonateMaxDebtMs || add >= kDonateMaxDebtMs - debt_ms_) debt_ms_ = kDonateMaxDebtMs;
    else debt_ms_ += add;
}

void DonateLedger::add_dev_time(u64 ms)
{
    if (ms == 0) return;
    paid_ms_ += ms;
    debt_ms_ = ms >= debt_ms_ ? 0 : debt_ms_ - ms;
}

double DonateLedger::effective_percent() const
{
    const u64 total = user_ms_ + paid_ms_;
    if (total == 0) return 0.0;
    return 100.0 * static_cast<double>(paid_ms_) / static_cast<double>(total);
}

} // namespace epz
