#include "json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace epz {

Json Json::null()
{
    return Json();
}

Json Json::boolean(bool v)
{
    Json j;
    j.type_ = Type::Bool;
    j.bool_ = v;
    return j;
}

Json Json::number(uint64_t v)
{
    Json j;
    j.type_ = Type::Number;
    j.is_int_ = true;
    j.uval_ = v;
    j.dval_ = static_cast<double>(v);
    return j;
}

Json Json::number(int64_t v)
{
    Json j;
    j.type_ = Type::Number;
    j.is_int_ = true;
    if (v < 0) {
        j.is_neg_ = true;
        j.uval_ = static_cast<uint64_t>(-(v + 1)) + 1;
    } else {
        j.uval_ = static_cast<uint64_t>(v);
    }
    j.dval_ = static_cast<double>(v);
    return j;
}

Json Json::number(double v)
{
    Json j;
    j.type_ = Type::Number;
    j.is_int_ = false;
    j.dval_ = v;
    return j;
}

Json Json::integer(bool negative, uint64_t magnitude)
{
    Json j;
    j.type_ = Type::Number;
    j.is_int_ = true;
    j.is_neg_ = negative;
    j.uval_ = magnitude;
    j.dval_ = negative ? -static_cast<double>(magnitude) : static_cast<double>(magnitude);
    return j;
}

Json Json::string(std::string v)
{
    Json j;
    j.type_ = Type::String;
    j.str_ = std::move(v);
    return j;
}

Json Json::array()
{
    Json j;
    j.type_ = Type::Array;
    return j;
}

Json Json::object()
{
    Json j;
    j.type_ = Type::Object;
    return j;
}

bool Json::bool_value(bool def) const
{
    return type_ == Type::Bool ? bool_ : def;
}

uint64_t Json::u64_value(uint64_t def) const
{
    if (type_ != Type::Number) return def;
    if (!is_int_) return dval_ >= 0 ? static_cast<uint64_t>(dval_) : def;
    if (is_neg_) return def;
    return uval_;
}

int64_t Json::i64_value(int64_t def) const
{
    if (type_ != Type::Number) return def;
    if (!is_int_) return static_cast<int64_t>(dval_);
    if (is_neg_) {
        if (uval_ > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1ULL) return def;
        return -static_cast<int64_t>(uval_ - 1) - 1;
    }
    if (uval_ > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) return def;
    return static_cast<int64_t>(uval_);
}

double Json::double_value(double def) const
{
    if (type_ != Type::Number) return def;
    if (!is_int_) return dval_;
    return is_neg_ ? -static_cast<double>(uval_) : static_cast<double>(uval_);
}

const std::string &Json::string_value() const
{
    static const std::string empty;
    return type_ == Type::String ? str_ : empty;
}

const Json *Json::find(const std::string &key) const
{
    if (type_ != Type::Object) return nullptr;
    for (const auto &kv : object_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Json *Json::find(const std::string &key)
{
    if (type_ != Type::Object) return nullptr;
    for (auto &kv : object_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Json &Json::set(const std::string &key, Json value)
{
    if (type_ != Type::Object) {
        type_ = Type::Object;
        object_.clear();
    }
    for (auto &kv : object_) {
        if (kv.first == key) {
            kv.second = std::move(value);
            return kv.second;
        }
    }
    object_.emplace_back(key, std::move(value));
    return object_.back().second;
}

Json &Json::push(Json value)
{
    if (type_ != Type::Array) {
        type_ = Type::Array;
        array_.clear();
    }
    array_.push_back(std::move(value));
    return array_.back();
}

static void dump_string(const std::string &s, std::string &out)
{
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

static void dump_value(const Json &j, std::string &out)
{
    switch (j.type()) {
    case Json::Type::Null:
        out += "null";
        break;
    case Json::Type::Bool:
        out += j.bool_value() ? "true" : "false";
        break;
    case Json::Type::Number: {
        char buf[64];
        if (j.is_integer()) {
            if (j.is_negative()) {
                const uint64_t mag = j.integer_magnitude();
                if (mag == 9223372036854775808ULL) {
                    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::numeric_limits<int64_t>::min()));
                } else {
                    std::snprintf(buf, sizeof(buf), "-%llu", static_cast<unsigned long long>(mag));
                }
            } else {
                std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(j.integer_magnitude()));
            }
            out += buf;
        } else {
            std::snprintf(buf, sizeof(buf), "%.17g", j.double_value());
            out += buf;
        }
        break;
    }
    case Json::Type::String:
        dump_string(j.string_value(), out);
        break;
    case Json::Type::Array: {
        out.push_back('[');
        bool first = true;
        for (const auto &v : j.array_items()) {
            if (!first) out.push_back(',');
            first = false;
            dump_value(v, out);
        }
        out.push_back(']');
        break;
    }
    case Json::Type::Object: {
        out.push_back('{');
        bool first = true;
        for (const auto &kv : j.object_items()) {
            if (!first) out.push_back(',');
            first = false;
            dump_string(kv.first, out);
            out.push_back(':');
            dump_value(kv.second, out);
        }
        out.push_back('}');
        break;
    }
    }
}

std::string Json::dump() const
{
    std::string out;
    out.reserve(128);
    dump_value(*this, out);
    return out;
}

namespace {

class Parser {
public:
    explicit Parser(const std::string &text) : s_(text) {}

    bool parse(Json &out, std::string *error)
    {
        skip_ws();
        if (!parse_value(out, 0)) {
            if (error) *error = err_;
            return false;
        }
        skip_ws();
        if (pos_ != s_.size()) {
            if (error) *error = "caractères en trop après le JSON";
            return false;
        }
        return true;
    }

private:
    const std::string &s_;
    size_t pos_ = 0;
    std::string err_;

    bool fail(const std::string &msg)
    {
        if (err_.empty()) err_ = msg + " (position " + std::to_string(pos_) + ")";
        return false;
    }

    void skip_ws()
    {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
            else break;
        }
    }

    bool parse_value(Json &out, int depth)
    {
        if (depth > 64) return fail("JSON trop imbriqué");
        if (pos_ >= s_.size()) return fail("JSON tronqué");
        const char c = s_[pos_];
        switch (c) {
        case 'n':
            if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; out = Json::null(); return true; }
            return fail("littéral invalide");
        case 't':
            if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; out = Json::boolean(true); return true; }
            return fail("littéral invalide");
        case 'f':
            if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out = Json::boolean(false); return true; }
            return fail("littéral invalide");
        case '"': {
            std::string v;
            if (!parse_string(v)) return false;
            out = Json::string(std::move(v));
            return true;
        }
        case '[': return parse_array(out, depth + 1);
        case '{': return parse_object(out, depth + 1);
        default:
            if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
            return fail("valeur JSON invalide");
        }
    }

    static void append_utf8(uint32_t cp, std::string &out)
    {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(uint32_t &v)
    {
        if (pos_ + 4 > s_.size()) return fail("\\u tronqué");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_++];
            int d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return fail("\\u invalide");
            v = (v << 4) | static_cast<uint32_t>(d);
        }
        return true;
    }

    bool parse_string(std::string &out)
    {
        if (pos_ >= s_.size() || s_[pos_] != '"') return fail("chaîne attendue");
        ++pos_;
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return fail("échappement tronqué");
                const char e = s_[pos_++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t lo = 0;
                            if (!parse_hex4(lo)) return false;
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            }
                        }
                    }
                    append_utf8(cp, out);
                    break;
                }
                default:
                    return fail("échappement invalide");
                }
            } else if (c < 0x20) {
                return fail("caractère de contrôle dans une chaîne");
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return fail("chaîne non terminée");
    }

    bool parse_number(Json &out)
    {
        const size_t start = pos_;
        bool neg = false;
        if (s_[pos_] == '-') {
            neg = true;
            ++pos_;
            if (pos_ >= s_.size()) return fail("nombre tronqué");
        }
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else {
            return fail("nombre invalide");
        }
        bool real = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            real = true;
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return fail("fraction invalide");
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            real = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return fail("exposant invalide");
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        const std::string token = s_.substr(start, pos_ - start);
        if (!real) {
            errno = 0;
            char *end = nullptr;
            const unsigned long long mag = std::strtoull(token.c_str() + (neg ? 1 : 0), &end, 10);
            if (errno == 0 && end && *end == '\0') {
                out = Json::integer(neg, static_cast<uint64_t>(mag));
                return true;
            }
            // Trop grand pour uint64 : on retombe sur un flottant.
        }
        errno = 0;
        char *end = nullptr;
        const double d = std::strtod(token.c_str(), &end);
        if (errno != 0 || !end || *end != '\0' || !std::isfinite(d)) return fail("nombre invalide");
        out = Json::number(d);
        return true;
    }

    bool parse_array(Json &out, int depth)
    {
        ++pos_; // [
        out = Json::array();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_ws();
            Json v;
            if (!parse_value(v, depth)) return false;
            out.push(std::move(v));
            skip_ws();
            if (pos_ >= s_.size()) return fail("tableau non terminé");
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return fail("séparateur de tableau attendu");
        }
    }

    bool parse_object(Json &out, int depth)
    {
        ++pos_; // {
        out = Json::object();
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') return fail("':' attendu");
            ++pos_;
            skip_ws();
            Json v;
            if (!parse_value(v, depth)) return false;
            out.set(key, std::move(v));
            skip_ws();
            if (pos_ >= s_.size()) return fail("objet non terminé");
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return fail("séparateur d'objet attendu");
        }
    }
};

} // namespace

bool Json::parse(const std::string &text, Json &out, std::string *error)
{
    Parser p(text);
    return p.parse(out, error);
}

} // namespace epz
