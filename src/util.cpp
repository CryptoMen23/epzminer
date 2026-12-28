#include "util.h"
#include "platform.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>

namespace epz {

u64 now_ms()
{
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

u64 steady_ms()
{
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string local_time_ms()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    const std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
    return buf;
}

std::string to_hex(const u8 *data, size_t size)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    out.resize(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out[i * 2]     = digits[data[i] >> 4];
        out[i * 2 + 1] = digits[data[i] & 15];
    }
    return out;
}

std::string to_hex(const std::vector<u8> &data)
{
    return to_hex(data.data(), data.size());
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool from_hex(const std::string &hex, std::vector<u8> &out)
{
    out.clear();
    if (hex.size() % 2 != 0) return false;
    out.resize(hex.size() / 2);
    for (size_t i = 0; i < out.size(); ++i) {
        const int hi = hex_nibble(hex[i * 2]);
        const int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            out.clear();
            return false;
        }
        out[i] = static_cast<u8>((hi << 4) | lo);
    }
    return true;
}

bool from_hex_fixed(const std::string &hex, u8 *out, size_t size)
{
    if (hex.size() != size * 2) return false;
    for (size_t i = 0; i < size; ++i) {
        const int hi = hex_nibble(hex[i * 2]);
        const int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<u8>((hi << 4) | lo);
    }
    return true;
}

std::string trim(const std::string &s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string upper(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool starts_with(const std::string &s, const std::string &prefix)
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(const std::string &s, const std::string &suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

u64 parse_u64(const std::string &s, bool *ok)
{
    const std::string t = trim(s);
    if (t.empty() || t[0] == '-') {
        if (ok) *ok = false;
        return 0;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 10);
    const bool good = (errno == 0 && end && *end == '\0');
    if (ok) *ok = good;
    return static_cast<u64>(v);
}

int parse_int(const std::string &s, int def, bool *ok)
{
    const std::string t = trim(s);
    if (t.empty()) {
        if (ok) *ok = false;
        return def;
    }
    errno = 0;
    char *end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    const bool good = (errno == 0 && end && *end == '\0');
    if (ok) *ok = good;
    return good ? static_cast<int>(v) : def;
}

u64 rand_u64()
{
    static thread_local std::mt19937_64 rng([] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(),
                          static_cast<unsigned>(std::chrono::high_resolution_clock::now().time_since_epoch().count()),
                          static_cast<unsigned>(current_pid())};
        return std::mt19937_64(seq);
    }());
    return rng();
}

u32 rand_u32()
{
    return static_cast<u32>(rand_u64() >> 16);
}

std::string format_diff(u64 diff)
{
    char buf[48];
    if (diff >= 1000000000ULL) {
        std::snprintf(buf, sizeof(buf), "%.2fG", static_cast<double>(diff) / 1e9);
    } else if (diff >= 1000000ULL) {
        std::snprintf(buf, sizeof(buf), "%.2fM", static_cast<double>(diff) / 1e6);
    } else if (diff >= 10000ULL) {
        std::snprintf(buf, sizeof(buf), "%.2fK", static_cast<double>(diff) / 1e3);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(diff));
    }
    return buf;
}

std::string format_hashrate(double hs)
{
    char buf[48];
    if (hs >= 1e9) {
        std::snprintf(buf, sizeof(buf), "%.2f GH/s", hs / 1e9);
    } else if (hs >= 1e6) {
        std::snprintf(buf, sizeof(buf), "%.2f MH/s", hs / 1e6);
    } else if (hs >= 1000.0) {
        std::snprintf(buf, sizeof(buf), "%.2f kH/s", hs / 1e3);
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f H/s", hs);
    }
    return buf;
}

std::string format_duration(u64 seconds)
{
    char buf[64];
    const u64 d = seconds / 86400;
    const u64 h = (seconds % 86400) / 3600;
    const u64 m = (seconds % 3600) / 60;
    const u64 s = seconds % 60;
    if (d > 0) {
        std::snprintf(buf, sizeof(buf), "%llud %02lluh %02llum", static_cast<unsigned long long>(d),
                      static_cast<unsigned long long>(h), static_cast<unsigned long long>(m));
    } else {
        std::snprintf(buf, sizeof(buf), "%02lluh %02llum %02llus", static_cast<unsigned long long>(h),
                      static_cast<unsigned long long>(m), static_cast<unsigned long long>(s));
    }
    return buf;
}

std::string hostname()
{
    char buf[256] = {};
#ifdef _WIN32
    net_init();
#endif
    if (gethostname(buf, sizeof(buf) - 1) != 0) return "inconnu";
    return std::string(buf);
}

} // namespace epz
