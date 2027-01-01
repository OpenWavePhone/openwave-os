// JSON that keeps its members in order and is written the way the earlier build files were: two spaces, plain ASCII
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Json {
public:
    enum class Kind { nothing, truth, number, text, list, object };

    Json() = default;
    Json(bool value) : kind(Kind::truth), yes(value) {}
    Json(int value) : Json(static_cast<long>(value)) {}
    Json(long value) : kind(Kind::number), text(std::to_string(value)) {}
    Json(unsigned long value) : kind(Kind::number), text(std::to_string(value)) {}
    Json(const char *value) : kind(Kind::text), text(value) {}
    Json(std::string value) : kind(Kind::text), text(std::move(value)) {}
    Json(const std::vector<std::string> &values);
    static Json list();
    static Json object(std::vector<std::pair<std::string, Json>> members = {});
    static Json parse(std::string_view source);      // throws std::runtime_error

    const Json *find(std::string_view name) const;   // nullptr if it isn't there
    Json &operator[](const std::string &name);       // adds it if it isn't there
    std::string word(std::string_view name, const std::string &otherwise = {}) const;
    std::vector<std::string> words(std::string_view name) const;
    bool is(std::string_view name) const;            // there, and neither false, empty nor zero
    long number() const;

    std::string dump(int spaces = 2, bool sorted = false) const;   // 0 spaces: on one line
    bool operator==(const Json &other) const;        // the order of members doesn't matter

    Kind kind = Kind::nothing;
    bool yes = false;
    std::string text;                                // also the digits of a number
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;

private:
    void dump(std::string &into, int spaces, bool sorted, int depth) const;
};
