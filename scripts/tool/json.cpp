#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <unordered_map>

namespace {

class Reader {
public:
    explicit Reader(std::string_view source) : source(source) {}

    Json document()
    {
        Json value = any();
        blanks();
        if (at != source.size())
            wrong("something follows the value");
        return value;
    }

private:
    [[noreturn]] void wrong(const std::string &what) const
    {
        throw std::runtime_error("Invalid JSON at character " + std::to_string(at) + ": " + what);
    }

    void blanks()
    {
        while (at < source.size() && std::string_view(" \t\r\n").find(source[at]) != std::string_view::npos)
            ++at;
    }

    bool take(std::string_view word)
    {
        if (source.substr(at, word.size()) != word)
            return false;
        at += word.size();
        return true;
    }

    Json any()
    {
        blanks();
        if (depth > 200)
            wrong("nested too deeply");
        if (take("{"))
            return object();
        if (take("["))
            return list();
        if (take("\""))
            return string();
        if (take("true"))
            return true;
        if (take("false"))
            return false;
        if (take("null"))
            return {};
        const size_t end = std::min(source.find_first_not_of("+-.0123456789eE", at), source.size());
        if (end == at || (source[at] != '-' && !(source[at] >= '0' && source[at] <= '9')))
            wrong("a value is missing");
        Json value;
        value.kind = Json::Kind::number;
        value.text = source.substr(at, end - at);
        at = end;
        return value;
    }

    Json object()
    {
        Json value = Json::object();
        std::unordered_map<std::string, size_t> places;
        ++depth;
        blanks();
        if (!take("}")) {
            do {
                blanks();
                if (!take("\""))
                    wrong("a name is missing");
                const std::string name = string();
                blanks();
                if (!take(":"))
                    wrong("a colon is missing");
                const auto [place, fresh] = places.try_emplace(name, value.members.size());
                if (fresh)
                    value.members.emplace_back(name, any());
                else
                    value.members[place->second].second = any();
                blanks();
            } while (take(","));
            if (!take("}"))
                wrong("the object doesn't end");
        }
        --depth;
        return value;
    }

    Json list()
    {
        Json value = Json::list();
        ++depth;
        blanks();
        if (!take("]")) {
            do {
                value.items.push_back(any());
                blanks();
            } while (take(","));
            if (!take("]"))
                wrong("the list doesn't end");
        }
        --depth;
        return value;
    }

    unsigned hexadecimal()
    {
        const std::string digits(source.substr(at, 4));
        if (digits.size() != 4 || digits.find_first_not_of("0123456789abcdefABCDEF") != digits.npos)
            wrong("invalid \\u");
        at += 4;
        return unsigned(std::strtoul(digits.c_str(), nullptr, 16));
    }

    std::string string()
    {
        std::string text;
        for (;;) {
            if (at >= source.size())
                wrong("the text doesn't end");
            const char c = source[at++];
            if (c == '"')
                return text;
            if (static_cast<unsigned char>(c) < 32)
                wrong("control character in a text");
            if (c != '\\') {
                text += c;
                continue;
            }
            const char kind = at < source.size() ? source[at++] : '\0';
            const size_t known = std::string_view("\"\\/bfnrt").find(kind);
            if (known != std::string_view::npos) {
                text += "\"\\/\b\f\n\r\t"[known];
            } else if (kind == 'u') {
                unsigned code = hexadecimal();
                if (code >= 0xd800 && code < 0xdc00 && take("\\u"))
                    code = 0x10000 + ((code - 0xd800) << 10) + (hexadecimal() - 0xdc00);
                if (code < 0x80) {
                    text += char(code);
                } else if (code < 0x800) {
                    text += {char(0xc0 | code >> 6), char(0x80 | (code & 63))};
                } else if (code < 0x10000) {
                    text += {char(0xe0 | code >> 12), char(0x80 | (code >> 6 & 63)), char(0x80 | (code & 63))};
                } else {
                    text += {char(0xf0 | code >> 18), char(0x80 | (code >> 12 & 63)), char(0x80 | (code >> 6 & 63)), char(0x80 | (code & 63))};
                }
            } else {
                wrong("unknown escape");
            }
        }
    }

    std::string_view source;
    size_t at = 0;
    int depth = 0;
};

void quote(std::string &into, const std::string &text)
{
    const auto escape = [&](unsigned code) {
        char part[8];
        std::snprintf(part, sizeof part, "\\u%04x", code);
        into += part;
    };
    into += '"';
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const size_t known = std::string_view("\"\\\b\f\n\r\t").find(char(c));
        if (known != std::string_view::npos) {
            into += {'\\', "\"\\bfnrt"[known]};
            ++i;
        } else if (c < 0x7f) {
            c < 32 ? escape(c) : into.push_back(char(c));
            ++i;
        } else {
            const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
            unsigned code = more == 3 ? c & 7u : more == 2 ? c & 15u : more == 1 ? c & 31u : c;
            for (int part = 1; part <= more && i + size_t(part) < text.size(); ++part)
                code = code << 6 | (static_cast<unsigned char>(text[i + size_t(part)]) & 63u);
            if (code >= 0x10000) {
                escape(0xd800 + ((code - 0x10000) >> 10));
                escape(0xdc00 + ((code - 0x10000) & 0x3ff));
            } else {
                escape(code);
            }
            i += size_t(more) + 1;
        }
    }
    into += '"';
}

} // namespace

Json::Json(const std::vector<std::string> &values) : kind(Kind::list), items(values.begin(), values.end()) {}

Json Json::list()
{
    Json value;
    value.kind = Kind::list;
    return value;
}

Json Json::object(std::vector<std::pair<std::string, Json>> members)
{
    Json value;
    value.kind = Kind::object;
    value.members = std::move(members);
    return value;
}

Json Json::parse(std::string_view source)
{
    return Reader(source).document();
}

const Json *Json::find(std::string_view name) const
{
    for (const auto &[each, value] : members)
        if (each == name)
            return &value;
    return nullptr;
}

Json &Json::operator[](const std::string &name)
{
    for (auto &[each, value] : members)
        if (each == name)
            return value;
    return members.emplace_back(name, Json()).second;
}

std::string Json::word(std::string_view name, const std::string &otherwise) const
{
    const Json *value = find(name);
    return value && value->kind == Kind::text ? value->text : otherwise;
}

std::vector<std::string> Json::words(std::string_view name) const
{
    std::vector<std::string> found;
    if (const Json *value = find(name))
        for (const Json &item : value->items)
            found.push_back(item.text);
    return found;
}

bool Json::is(std::string_view name) const
{
    const Json *value = find(name);
    if (!value)
        return false;
    switch (value->kind) {
    case Kind::nothing: return false;
    case Kind::truth: return value->yes;
    case Kind::number: return std::strtod(value->text.c_str(), nullptr) != 0;
    case Kind::text: return !value->text.empty();
    case Kind::list: return !value->items.empty();
    case Kind::object: return !value->members.empty();
    }
    return false;
}

long Json::number() const
{
    return std::strtol(text.c_str(), nullptr, 10);
}

std::string Json::dump(int spaces, bool sorted) const
{
    std::string text;
    dump(text, spaces, sorted, 0);
    return text;
}

void Json::dump(std::string &into, int spaces, bool sorted, int depth) const
{
    const auto line = [&](int level, bool first) {
        if (!first)
            into += spaces ? "," : ", ";
        if (spaces)
            into += '\n' + std::string(size_t(spaces * level), ' ');
    };
    switch (kind) {
    case Kind::nothing: into += "null"; break;
    case Kind::truth: into += yes ? "true" : "false"; break;
    case Kind::number: into += text; break;
    case Kind::text: quote(into, text); break;
    case Kind::list:
        into += '[';
        for (size_t i = 0; i < items.size(); ++i) {
            line(depth + 1, i == 0);
            items[i].dump(into, spaces, sorted, depth + 1);
        }
        if (!items.empty())
            line(depth, true);
        into += ']';
        break;
    case Kind::object: {
        std::vector<const std::pair<std::string, Json> *> order;
        for (const auto &member : members)
            order.push_back(&member);
        if (sorted)
            std::sort(order.begin(), order.end(), [](const auto *a, const auto *b) { return a->first < b->first; });
        into += '{';
        for (size_t i = 0; i < order.size(); ++i) {
            line(depth + 1, i == 0);
            quote(into, order[i]->first);
            into += ": ";
            order[i]->second.dump(into, spaces, sorted, depth + 1);
        }
        if (!order.empty())
            line(depth, true);
        into += '}';
        break;
    }
    }
}

bool Json::operator==(const Json &other) const
{
    if (kind != other.kind || yes != other.yes || text != other.text || items != other.items || members.size() != other.members.size())
        return false;
    return std::all_of(members.begin(), members.end(), [&](const auto &member) {
        const Json *value = other.find(member.first);
        return value && *value == member.second;
    });
}
