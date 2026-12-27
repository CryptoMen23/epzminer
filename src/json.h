#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace epz {

// Petit DOM JSON autonome (parseur + sérialiseur). Aucune dépendance externe.
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json null();
    static Json boolean(bool v);
    static Json number(uint64_t v);
    static Json number(int64_t v);
    static Json number(double v);
    static Json integer(bool negative, uint64_t magnitude);
    static Json string(std::string v);
    static Json array();
    static Json object();

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_integer() const { return type_ == Type::Number && is_int_; }
    bool is_negative() const { return type_ == Type::Number && is_neg_; }
    uint64_t integer_magnitude() const { return uval_; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool bool_value(bool def = false) const;
    uint64_t u64_value(uint64_t def = 0) const;
    int64_t i64_value(int64_t def = 0) const;
    double double_value(double def = 0.0) const;
    const std::string &string_value() const;

    const Json *find(const std::string &key) const;
    Json *find(const std::string &key);
    bool has(const std::string &key) const { return find(key) != nullptr; }

    Json &set(const std::string &key, Json value);
    Json &push(Json value);

    const std::vector<Json> &array_items() const { return array_; }
    const std::vector<std::pair<std::string, Json>> &object_items() const { return object_; }
    const std::string &key_at(size_t i) const { return object_[i].first; }

    std::string dump() const;
    static bool parse(const std::string &text, Json &out, std::string *error = nullptr);

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    bool is_int_ = false;
    bool is_neg_ = false;
    uint64_t uval_ = 0;
    double dval_ = 0.0;
    std::string str_;
    std::vector<Json> array_;
    std::vector<std::pair<std::string, Json>> object_;
};

} // namespace epz
