#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace epz {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

u64 now_ms();
u64 steady_ms();

std::string local_time_ms();          // "YYYY-MM-DD HH:MM:SS.mmm" (heure locale)
std::string to_hex(const u8 *data, size_t size);
std::string to_hex(const std::vector<u8> &data);
bool from_hex(const std::string &hex, std::vector<u8> &out);
bool from_hex_fixed(const std::string &hex, u8 *out, size_t size);

std::string trim(const std::string &s);
std::string lower(std::string s);
std::string upper(std::string s);
bool starts_with(const std::string &s, const std::string &prefix);
bool ends_with(const std::string &s, const std::string &suffix);

u64 parse_u64(const std::string &s, bool *ok = nullptr);
int parse_int(const std::string &s, int def = 0, bool *ok = nullptr);

u32 rand_u32();
u64 rand_u64();

std::string format_diff(u64 diff);     // nombre lisible (entier ou suffixe K/M/G)
std::string format_hashrate(double hs);
std::string format_duration(u64 seconds);
std::string hostname();

} // namespace epz
