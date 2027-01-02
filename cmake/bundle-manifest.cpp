// bundle-manifest: makes the manifest.json and the desktop entry of an app from its Application.toml. OpenWaveBundle.cmake
// compiles this file by itself and starts it, also in an SDK, so it needs nothing but the standard library (C++17).
#include "bundle-manifest.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

struct Member;
struct Value {
    enum Kind { text, integer, number, boolean, list, table } kind = text;
    std::string string;
    long long whole = 0; // also 0 or 1 for a boolean
    std::vector<Value> items;
    std::vector<Member> members;
    bool closed = false; // a table that may not get more members

    Value *find(const std::string &name);
};
struct Member {
    std::string name;
    Value value;
};

Value *Value::find(const std::string &name)
{
    for (auto &member : members)
        if (member.name == name)
            return &member.value;
    return nullptr;
}

void add_utf8(std::string &text, unsigned long code)
{
    if (code < 0x80) {
        text += char(code);
    } else if (code < 0x800) {
        text += char(0xc0 | code >> 6);
        text += char(0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
        text += char(0xe0 | code >> 12);
        text += char(0x80 | (code >> 6 & 0x3f));
        text += char(0x80 | (code & 0x3f));
    } else {
        text += char(0xf0 | code >> 18);
        text += char(0x80 | (code >> 12 & 0x3f));
        text += char(0x80 | (code >> 6 & 0x3f));
        text += char(0x80 | (code & 0x3f));
    }
}

// The characters of a text. Throws if it isn't UTF-8.
std::vector<unsigned long> characters(const std::string &text)
{
    std::vector<unsigned long> codes;
    for (size_t at = 0; at < text.size();) {
        const unsigned char first = text[at++];
        const int more = first < 0x80 ? 0 : first >> 5 == 6 ? 1 : first >> 4 == 14 ? 2 : first >> 3 == 30 ? 3 : -1;
        unsigned long code = more <= 0 ? first : first & (0x3f >> more);
        for (int count = 0; count < more; ++count) {
            if (at >= text.size() || (text[at] & 0xc0) != 0x80)
                throw std::runtime_error("the file is not UTF-8");
            code = code << 6 | (text[at++] & 0x3f);
        }
        const unsigned long least[] = {0, 0x80, 0x800, 0x10000};
        if (more < 0 || code < least[more] || code > 0x10ffff || (code >= 0xd800 && code < 0xe000))
            throw std::runtime_error("the file is not UTF-8");
        codes.push_back(code);
    }
    return codes;
}

bool is_control(unsigned long code)
{
    return code < 32 || code == 127;
}

// Reads TOML. Dates and [[lists of tables]] are refused, because no application file has a use for them.
class Reader {
public:
    explicit Reader(const std::string &text) : source(text) { characters(text); }

    Value read()
    {
        Value document;
        document.kind = Value::table;
        Value *table = &document;
        while (skip_lines(), at < source.size()) {
            if (take('[')) {
                if (peek() == '[')
                    fail("lists of tables are not used in this file");
                table = &open_table(document);
            } else {
                read_pair(*table);
            }
            end_line();
        }
        return document;
    }

private:
    [[noreturn]] void fail(const std::string &problem) const
    {
        const auto line = 1 + std::count(source.begin(), source.begin() + std::ptrdiff_t(std::min(at, source.size())), '\n');
        throw std::runtime_error(problem + " (line " + std::to_string(line) + ')');
    }

    char peek(size_t ahead = 0) const { return at + ahead < source.size() ? source[at + ahead] : '\0'; }

    bool take(char wanted)
    {
        if (at >= source.size() || source[at] != wanted)
            return false;
        ++at;
        return true;
    }

    bool take(const char *wanted)
    {
        const std::string text = wanted;
        if (source.compare(at, text.size(), text))
            return false;
        at += text.size();
        return true;
    }

    void skip_spaces()
    {
        while (peek() == ' ' || peek() == '\t')
            ++at;
    }

    void skip_comment()
    {
        if (!take('#'))
            return;
        while (at < source.size() && source[at] != '\n') {
            if (is_control(static_cast<unsigned char>(source[at])) && source[at] != '\t' && !(source[at] == '\r' && peek(1) == '\n'))
                fail("control character in a comment");
            ++at;
        }
    }

    bool new_line() { return take("\r\n") || take('\n'); }

    void skip_lines()
    {
        do {
            skip_spaces();
            skip_comment();
        } while (new_line());
    }

    void end_line()
    {
        skip_spaces();
        skip_comment();
        if (at < source.size() && !new_line())
            fail("something is left at the end of the line");
    }

    std::string read_name()
    {
        if (peek() == '"' || peek() == '\'') {
            if (source.compare(at, 3, "\"\"\"") == 0 || source.compare(at, 3, "'''") == 0)
                fail("a name can't have several lines");
            return read_string();
        }
        const size_t start = at;
        while (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_' || peek() == '-')
            ++at;
        if (at == start)
            fail("a name is missing");
        return source.substr(start, at - start);
    }

    std::vector<std::string> read_names()
    {
        std::vector<std::string> names;
        do {
            skip_spaces();
            names.push_back(read_name());
            skip_spaces();
        } while (take('.'));
        return names;
    }

    Value &add(Value &table, const std::string &name, Value::Kind kind)
    {
        table.members.push_back({name, {}});
        table.members.back().value.kind = kind;
        return table.members.back().value;
    }

    Value &open_table(Value &document)
    {
        Value *table = &document;
        bool fresh = false;
        for (const std::string &name : read_names()) {
            Value *next = table->find(name);
            fresh = !next;
            if (!next)
                next = &add(*table, name, Value::table);
            if (next->kind != Value::table || next->closed)
                fail("\"" + name + "\" has a value already");
            table = next;
        }
        if (!take(']'))
            fail("] is missing");
        if (!fresh && !table->members.empty() && !only_tables(*table))
            fail("the table is there twice");
        if (!opened.insert(table_name(document, *table)).second)
            fail("the table is there twice");
        return *table;
    }

    static bool only_tables(const Value &table)
    {
        return std::all_of(table.members.begin(), table.members.end(), [](const auto &member) { return member.value.kind == Value::table; });
    }

    static std::string table_name(const Value &in, const Value &wanted)
    {
        for (const auto &member : in.members) {
            if (&member.value == &wanted)
                return member.name;
            if (const std::string below = table_name(member.value, wanted); !below.empty())
                return member.name + '\0' + below;
        }
        return {};
    }

    void read_pair(Value &into)
    {
        const std::vector<std::string> names = read_names();
        if (!take('='))
            fail("= is missing");
        Value *table = &into;
        for (size_t part = 0; part + 1 < names.size(); ++part) {
            Value *next = table->find(names[part]);
            if (!next)
                next = &add(*table, names[part], Value::table);
            if (next->kind != Value::table || next->closed)
                fail("\"" + names[part] + "\" has a value already");
            table = next;
        }
        if (table->find(names.back()))
            fail("\"" + names.back() + "\" is there twice");
        skip_spaces();
        table->members.push_back({names.back(), read_value()});
    }

    Value read_value()
    {
        Value value;
        const char first = peek();
        if (first == '"' || first == '\'') {
            value.string = read_string();
        } else if (first == '[') {
            value.kind = Value::list;
            ++at;
            while (skip_lines(), !take(']')) {
                value.items.push_back(read_value());
                skip_lines();
                if (peek() != ']' && !take(','))
                    fail("the list has no end");
            }
        } else if (first == '{') {
            value.kind = Value::table;
            ++at;
            skip_spaces();
            for (bool more = !take('}'); more;) {
                read_pair(value);
                skip_spaces();
                more = take(',');
                if (!more && !take('}'))
                    fail("} is missing");
            }
            close(value);
        } else {
            read_word(value);
        }
        return value;
    }

    static void close(Value &table)
    {
        table.closed = true;
        for (auto &member : table.members)
            if (member.value.kind == Value::table)
                close(member.value);
    }

    // true, false or a number
    void read_word(Value &value)
    {
        const size_t start = at;
        while (std::isalnum(static_cast<unsigned char>(peek())) || (peek() && std::string("+-._:").find(peek()) != std::string::npos))
            ++at;
        std::string word = source.substr(start, at - start);
        if (word == "true" || word == "false") {
            value.kind = Value::boolean;
            value.whole = word == "true";
            return;
        }
        for (size_t place; (place = word.find('_')) != std::string::npos; word.erase(place, 1))
            if (!place || place + 1 == word.size() || !std::isxdigit(static_cast<unsigned char>(word[place - 1]))
                || !std::isxdigit(static_cast<unsigned char>(word[place + 1])))
                fail("\"" + word + "\" is not a number");
        const bool sign = !word.empty() && (word[0] == '+' || word[0] == '-');
        const std::string digits = word.substr(sign);
        const auto only = [&](const std::string &text, const char *allowed) {
            return !text.empty() && text.find_first_not_of(allowed) == std::string::npos;
        };
        try {
            value.kind = Value::integer;
            if (only(digits, "0123456789") && (digits.size() == 1 || digits[0] != '0'))
                value.whole = std::stoll(word);
            else if (!sign && digits.compare(0, 2, "0x") == 0 && only(digits.substr(2), "0123456789abcdefABCDEF"))
                value.whole = std::stoll(digits.substr(2), nullptr, 16);
            else if (!sign && digits.compare(0, 2, "0o") == 0 && only(digits.substr(2), "01234567"))
                value.whole = std::stoll(digits.substr(2), nullptr, 8);
            else if (!sign && digits.compare(0, 2, "0b") == 0 && only(digits.substr(2), "01"))
                value.whole = std::stoll(digits.substr(2), nullptr, 2);
            else if (is_float(digits))
                value.kind = Value::number;
            else
                fail(word.empty() ? "a value is missing" : "\"" + word + "\" is not a value (texts need quotation marks)");
        } catch (const std::out_of_range &) {
            fail(word + " is too big");
        }
    }

    static bool is_float(const std::string &text)
    {
        if (text == "inf" || text == "nan")
            return true;
        size_t place = 0;
        const auto digits = [&] {
            const size_t start = place;
            while (place < text.size() && std::isdigit(static_cast<unsigned char>(text[place])))
                ++place;
            return place - start;
        };
        const size_t before = digits();
        if (!before || (before > 1 && text[0] == '0'))
            return false;
        if (place < text.size() && text[place] == '.') {
            ++place;
            if (!digits())
                return false;
        }
        if (place < text.size() && (text[place] == 'e' || text[place] == 'E')) {
            ++place;
            if (place < text.size() && (text[place] == '+' || text[place] == '-'))
                ++place;
            if (!digits())
                return false;
        }
        return place == text.size();
    }

    std::string read_string()
    {
        const char mark = source[at];
        const std::string three(3, mark);
        const bool several_lines = source.compare(at, 3, three) == 0;
        at += several_lines ? 3 : 1;
        if (several_lines)
            new_line();
        std::string text;
        while (true) {
            if (at >= source.size())
                fail("a text has no end");
            if (several_lines ? source.compare(at, 3, three) == 0 : source[at] == mark)
                break;
            const char character = source[at];
            if (character == '\\' && mark == '"') {
                ++at;
                read_escape(text, several_lines);
                continue;
            }
            if (several_lines && new_line()) {
                text += '\n';
                continue;
            }
            if (is_control(static_cast<unsigned char>(character)) && character != '\t')
                fail("a text has no end, or has a control character");
            text += character;
            ++at;
        }
        at += several_lines ? 3 : 1;
        // Up to two quotation marks may stand right before the end.
        for (int more = 0; several_lines && more < 2 && take(mark); ++more)
            text += mark;
        return text;
    }

    void read_escape(std::string &text, bool several_lines)
    {
        static const std::string names = "btnfr\"\\", meanings = "\b\t\n\f\r\"\\";
        const char name = peek();
        if (several_lines && (name == ' ' || name == '\t' || name == '\r' || name == '\n')) { // the line goes on in the next one
            skip_spaces();
            if (!new_line())
                fail("a wrong \\ in a text");
            do
                skip_spaces();
            while (new_line());
            return;
        }
        ++at;
        if (const size_t place = names.find(name); name && place != std::string::npos) {
            text += meanings[place];
            return;
        }
        const size_t length = name == 'u' ? 4 : name == 'U' ? 8 : 0;
        const std::string code = source.substr(std::min(at, source.size()), length);
        if (!length || code.size() != length || code.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            fail("a wrong \\ in a text");
        const unsigned long number = std::stoul(code, nullptr, 16);
        if (number > 0x10ffff || (number >= 0xd800 && number < 0xe000))
            fail("a wrong \\ in a text");
        add_utf8(text, number);
        at += length;
    }

    const std::string source;
    size_t at = 0;
    std::set<std::string> opened;
};

// A text in JSON. Characters outside of ASCII are written as \u....
std::string quoted(const std::string &text)
{
    std::string result = "\"";
    const auto escape = [&](unsigned long code) {
        char part[8];
        std::snprintf(part, sizeof part, "\\u%04lx", code);
        result += part;
    };
    for (const unsigned long code : characters(text)) {
        static const std::string names = "\"\\bfnrt", meanings = "\"\\\b\f\n\r\t";
        if (const size_t place = code && code < 128 ? meanings.find(char(code)) : std::string::npos; place != std::string::npos) {
            result += '\\';
            result += names[place];
        } else if (code >= 32 && code < 127) {
            result += char(code);
        } else if (code >= 0x10000) {
            escape(0xd800 + ((code - 0x10000) >> 10));
            escape(0xdc00 + ((code - 0x10000) & 0x3ff));
        } else {
            escape(code);
        }
    }
    return result + '"';
}

bool every(const std::string &text, const char *allowed, size_t most)
{
    return !text.empty() && text.size() <= most && text.find_first_not_of(allowed) == std::string::npos;
}

#define LOWER "abcdefghijklmnopqrstuvwxyz"
#define UPPER "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
#define DIGITS "0123456789"

// com.example.app: three or more parts
bool is_id(const std::string &id)
{
    if (!every(id, LOWER UPPER DIGITS "._-", 128) || !std::isalpha(static_cast<unsigned char>(id[0])))
        return false;
    std::istringstream parts(id + '.');
    int count = 0;
    for (std::string part; std::getline(parts, part, '.'); ++count)
        if (part.empty() || !std::isalnum(static_cast<unsigned char>(part[0])))
            return false;
    return count >= 3;
}

bool is_permission(const std::string &name)
{
    return every(name, LOWER UPPER DIGITS "_.-", 128) && std::isalnum(static_cast<unsigned char>(name[0]));
}

bool is_extension(const std::string &name)
{
    return every(name, LOWER DIGITS, 16);
}

bool is_category(const std::string &name)
{
    return every(name, LOWER UPPER DIGITS "-", 32) && std::isalpha(static_cast<unsigned char>(name[0]));
}

bool is_scheme(const std::string &name)
{
    return every(name, LOWER DIGITS "+.-", 32) && std::islower(static_cast<unsigned char>(name[0]));
}

bool is_mime_type(const std::string &name)
{
    const size_t slash = name.find('/');
    if (slash == std::string::npos)
        return false;
    for (const std::string &part : {name.substr(0, slash), name.substr(slash + 1)})
        if (!every(part, LOWER DIGITS "!#$&^_.+-", 127) || !std::isalnum(static_cast<unsigned char>(part[0])))
            return false;
    return true;
}

// A path that stays inside the bundle
bool is_relative(const std::string &path)
{
    if (path.empty() || path[0] == '/' || path.find('\\') != std::string::npos || path.find('\0') != std::string::npos)
        return false;
    std::istringstream parts(path.back() == '/' ? path + '/' : path);
    for (std::string part; std::getline(parts, part, '/');)
        if (part.empty() || part == "." || part == "..")
            return false;
    return true;
}

bool starts(const std::string &text, const std::string &start)
{
    return text.compare(0, start.size(), start) == 0;
}

using Words = std::vector<std::string>;

// What an application file says, checked. Everything that is wrong is collected, so that one look shows it all.
class Application {
public:
    Application(const std::string &toml, bool system) : document(Reader(toml).read()), system(system)
    {
        static const std::set<std::string> known = {
            "schema", "id", "name", "version", "kind", "executable", "icon", "runtime", "single_instance", "accepts_paths", "arguments",
            "sandbox", "permissions", "opens", "mime_types", "developer", "categories", "uri_schemes", "comment", "draw_under_status_bar",
            "ui_scale", "background_refresh"};
        for (const auto &member : document.members)
            if (!known.count(member.name) && !(system && (member.name == "role" || member.name == "windowless")))
                problem("unknown key \"" + member.name + "\"");
        const Value *schema = document.find("schema");
        if (!schema || schema->kind != Value::integer || schema->whole != 1)
            problem("schema must be 1");
        id = text("id"), name = text("name"), version = text("version");
        for (const auto &[key, value] : {std::pair("id", id), std::pair("name", name), std::pair("version", version)})
            if (value.empty())
                problem(std::string(key) + " is required");
        if (!is_id(id))
            problem("id is not a valid application ID");
        if (!system && (starts(id, "com.openwave.") || starts(id, "org.openwave.android.") || starts(id, "org.openwave.webapp.")))
            problem("id is in a reserved namespace");
        if (system && !starts(id, "com.openwave."))
            problem("a system bundle must use the com.openwave. namespace");

        const std::string kind = text("kind", "application");
        executable = text("executable");
        if (kind != "application" && kind != "library")
            problem("kind must be \"application\" or \"library\"");
        if (kind == "application" && (!is_relative(executable) || !starts(executable, "bin/") || executable.size() <= 4))
            problem("executable must be a relative path below bin/");
        if (kind != "application" && !executable.empty())
            problem("a library has no executable");
        if (text("runtime", "openwave-qt") != "openwave-qt")
            problem("runtime must be \"openwave-qt\"");
        read_rights();

        icon = text("icon");
        if (!icon.empty() && !is_relative(icon))
            problem("icon must be a relative path inside the bundle");
        arguments = words(document.find("arguments"), 16, false, "invalid arguments",
                          [](const std::string &argument) { return characters(argument).size() <= 4096; });
        single_instance = yes("single_instance", true);
        accepts_paths = yes("accepts_paths");
        read_associations();
        developer = line("developer"), comment = line("comment");
        draw_under_status_bar = yes("draw_under_status_bar");
        windowless = yes("windowless");
        background_refresh = yes("background_refresh");
        if (const Value *scale = document.find("ui_scale")) {
            if (scale->kind != Value::integer || scale->whole < 1 || scale->whole > 3)
                problem("ui_scale must be 1, 2 or 3");
            ui_scale = scale->whole;
        }
        role = text("role");
        if (!problems.empty())
            throw std::runtime_error(problems);
    }

    std::string manifest() const
    {
        std::string json = "{\n  \"schemaVersion\": 1";
        const auto add = [&](const char *key, const std::string &value) { json += std::string(",\n  \"") + key + "\": " + value; };
        const auto list = [](const Words &items, const std::string &indent) {
            std::string text;
            for (const std::string &item : items)
                text += (text.empty() ? "" : ",") + ("\n" + indent + "  ") + quoted(item);
            return text.empty() ? "[]" : '[' + text + '\n' + indent + ']';
        };
        const auto flag = [](bool value) { return value ? "true" : "false"; };
        add("id", quoted(id));
        add("name", quoted(name));
        add("version", quoted(version));
        add("type", system ? "\"system\"" : "\"application\"");
        add("executable", quoted(executable));
        add("runtime", "\"openwave-qt\"");
        add("developer", quoted(developer));
        add("mimeTypes", list(mime_types, "  "));
        if (!icon.empty())
            add("icon", quoted(icon));
        add("sandbox", "{\n    \"enabled\": true,\n    \"profile\": \"standard\""
                           + (requires_.empty() ? std::string() : ",\n    \"requires\": " + list(requires_, "    ")) + "\n  }");
        add("permissions", list(permissions, "  "));
        add("singleInstance", flag(single_instance));
        add("acceptsPaths", flag(accepts_paths));
        if (draw_under_status_bar)
            add("drawUnderStatusBar", "true");
        if (windowless)
            add("windowless", "true");
        if (background_refresh)
            add("backgroundRefresh", "true");
        if (ui_scale > 1)
            add("uiScale", std::to_string(ui_scale));
        for (const auto &[key, items] : {std::pair("arguments", &arguments), std::pair("opens", &opens), std::pair("categories", &categories),
                                         std::pair("uriSchemes", &uri_schemes)})
            if (!items->empty())
                add(key, list(*items, "  "));
        if (!comment.empty())
            add("comment", quoted(comment));
        if (!role.empty())
            add("role", quoted(role));
        return json + "\n}\n";
    }

    std::string desktop_entry() const
    {
        if (executable.empty())
            return {};
        const auto line = [](const std::string &text) { // a name must not be able to add lines of its own
            std::string safe;
            for (const char character : text)
                safe += is_control(static_cast<unsigned char>(character)) ? std::string(" ") : character == '\\' ? "\\\\" : std::string(1, character);
            return safe;
        };
        const auto list = [](const Words &items) {
            std::string text;
            for (const std::string &item : items)
                text += item + ';';
            return text;
        };
        Words types = mime_types;
        for (const std::string &scheme : uri_schemes)
            types.push_back("x-scheme-handler/" + scheme);
        const bool files = accepts_paths && (!mime_types.empty() || !opens.empty());
        std::string entry = "[Desktop Entry]\nType=Application\nVersion=1.0\nName=" + line(name) + '\n';
        if (!comment.empty())
            entry += "Comment=" + line(comment) + '\n';
        entry += "Exec=/System/Services/openwave-launch " + id + (files ? " %F" : !uri_schemes.empty() ? " %U" : accepts_paths ? " %F" : "") + '\n';
        if (!icon.empty())
            entry += (system ? "Icon=/System/Applications/" : "Icon=/Applications/") + id + '/' + icon + '\n';
        entry += "Terminal=false\n";
        if (role == "compositor")
            entry += "NoDisplay=true\n";
        if (!categories.empty())
            entry += "Categories=" + list(categories) + '\n';
        if (!types.empty())
            entry += "MimeType=" + list(types) + '\n';
        entry += "X-OpenWave-AppId=" + id + '\n';
        if (accepts_paths)
            entry += "X-OpenWave-AcceptsPaths=true\n";
        return entry;
    }

private:
    void problem(const std::string &text) { problems += (problems.empty() ? "" : "; ") + text; }

    std::string text(const std::string &key, const std::string &otherwise = {})
    {
        const Value *value = document.find(key);
        if (!value)
            return otherwise;
        if (value->kind != Value::text)
            problem(key + " must be a text");
        return value->string;
    }

    // A short text without line breaks
    std::string line(const std::string &key)
    {
        const std::string value = text(key);
        const auto codes = characters(value);
        if (codes.size() > 256 || std::any_of(codes.begin(), codes.end(), is_control))
            problem("invalid " + key);
        return value;
    }

    bool yes(const std::string &key, bool otherwise = false)
    {
        const Value *value = document.find(key);
        if (value && value->kind != Value::boolean)
            problem(key + " must be true or false");
        return value ? value->whole : otherwise;
    }

    Words words(const Value *value, size_t most, bool distinct, const std::string &complaint, const std::function<bool(const std::string &)> &fits)
    {
        Words list;
        if (!value)
            return list;
        bool good = value->kind == Value::list && value->items.size() <= most;
        for (const Value &item : value->items) {
            good = good && item.kind == Value::text && fits(item.string);
            list.push_back(item.string);
        }
        if (!good || (distinct && std::set<std::string>(list.begin(), list.end()).size() != list.size()))
            problem(complaint);
        return list;
    }

    // A table with no other keys than the given ones
    Value *table(const std::string &key, const std::set<std::string> &keys, const std::string &complaint)
    {
        Value *value = document.find(key);
        if (!value)
            return nullptr;
        if (value->kind == Value::table && std::all_of(value->members.begin(), value->members.end(), [&](const auto &member) { return keys.count(member.name); }))
            return value;
        problem(complaint);
        return nullptr;
    }

    void read_rights()
    {
        static const std::set<std::string> protections = {"landlock", "uid", "cgroups-v2", "selinux"};
        if (Value *sandbox = table("sandbox", {"profile", "requires"}, "sandbox accepts only profile and requires")) {
            if (const Value *profile = sandbox->find("profile"); profile && profile->string != "standard")
                problem("sandbox.profile must be \"standard\"");
            requires_ = words(sandbox->find("requires"), 64, false, "unsupported sandbox requirement",
                              [](const std::string &name) { return protections.count(name) != 0; });
        }
        if (Value *wanted = table("permissions", {"request"}, "permissions accepts only request"))
            permissions = words(wanted->find("request"), 64, true, "invalid permission list", is_permission);
    }

    void read_associations()
    {
        opens = words(document.find("opens"), 32, true, "opens must list at most 32 distinct lowercase file extensions", is_extension);
        mime_types = words(document.find("mime_types"), 64, true, "invalid MIME types", is_mime_type);
        categories = words(document.find("categories"), 8, true, "categories must list at most 8 distinct Freedesktop category names", is_category);
        uri_schemes = words(document.find("uri_schemes"), 16, true, "uri_schemes must list at most 16 distinct lowercase URI schemes", is_scheme);
        for (const auto &[key, list] : {std::pair("opens", &opens), std::pair("mime_types", &mime_types), std::pair("uri_schemes", &uri_schemes)})
            if (!list->empty() && !accepts_paths)
                problem(std::string(key) + " requires accepts_paths = true");
    }

    Value document;
    const bool system;
    std::string problems;
    std::string id, name, version, executable, icon, developer, comment, role;
    Words arguments, opens, mime_types, categories, uri_schemes, permissions, requires_;
    bool single_instance = true, accepts_paths = false, draw_under_status_bar = false, windowless = false, background_refresh = false;
    long long ui_scale = 1;
};

} // namespace

Bundle make_bundle(const std::string &application_toml, bool system)
{
    const Application application(application_toml, system);
    return {application.manifest(), application.desktop_entry()};
}

#ifndef OPENWAVE_TOOL
int main(int count, char **given)
{
    bool system = false;
    std::string desktop;
    Words files;
    for (int place = 1; place < count; ++place) {
        const std::string word = given[place];
        if (word == "--system")
            system = true;
        else if (word == "--desktop" && place + 1 < count)
            desktop = given[++place];
        else
            files.push_back(word);
    }
    if (files.size() != 2 || starts(files[0], "--") || starts(files[1], "--")) {
        std::fputs("Usage: bundle-manifest Application.toml manifest.json [--system] [--desktop FILE]\n", stderr);
        return 2;
    }
    try {
        std::ifstream source(files[0], std::ios::binary);
        if (!source)
            throw std::runtime_error("the file can't be read");
        const Bundle bundle = make_bundle(std::string(std::istreambuf_iterator<char>(source), {}), system);
        const auto write = [](const std::string &file, const std::string &text) {
            std::ofstream to(file, std::ios::binary);
            if (!(to << text).flush())
                throw std::runtime_error(file + " can't be written");
        };
        write(files[1], bundle.manifest);
        if (!desktop.empty() && !bundle.desktop_entry.empty())
            write(desktop, bundle.desktop_entry);
    } catch (const std::exception &problem) {
        std::fprintf(stderr, "%s: %s\n", files[0].c_str(), problem.what());
        return 1;
    }
    return 0;
}
#endif
