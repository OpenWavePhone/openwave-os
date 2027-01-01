#include "logs.h"

#include <algorithm>
#include <cctype>
#include <ctime>

namespace {

bool is_blank(char c)
{
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

std::string lowercase(std::string text)
{
    for (char &c : text)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

size_t after_blanks(const std::string &text, size_t at)
{
    while (at < text.size() && is_blank(text[at]))
        ++at;
    return at;
}

// Skips WORD and the blanks that have to follow it
size_t after_word(const std::string &text, size_t at, std::string_view word)
{
    if (text.compare(at, word.size(), word) != 0)
        return at;
    const size_t end = after_blanks(text, at + word.size());
    return end > at + word.size() && end < text.size() ? end : at;
}

using Place = std::pair<size_t, size_t>;                                       // from and to; empty if there is none

size_t word_end(const std::string &text, size_t at, std::string_view also = {})
{
    while (at < text.size() && !is_blank(text[at]) && also.find(text[at]) == std::string_view::npos)
        ++at;
    return at;
}

// "token=abc" or "Authorization: Bearer abc"
Place named_secret(const std::string &low, size_t at)
{
    for (const std::string_view name : {"token", "passwd", "password", "secret", "apikey", "api_key", "api-key", "authorization", "credential"}) {
        if (low.compare(at, name.size(), name) != 0)
            continue;
        size_t from = at + name.size();
        if (from < low.size() && low[from] == 's')
            ++from;
        if (from == low.size() || (low[from] != '=' && low[from] != ':'))
            continue;
        from = after_blanks(low, from + 1);
        for (const char *kind : {"bearer", "basic"})
            if (const size_t behind = after_word(low, from, kind); behind != from)
                return {behind, word_end(low, behind)};
        return {from, word_end(low, from)};
    }
    return {at, at};
}

// "Bearer abc"
Place bearer_secret(const std::string &low, size_t at)
{
    const size_t from = after_word(low, at, "bearer");
    return {from, from == at ? at : word_end(low, from)};
}

// https://name:password@host
Place address_secret(const std::string &low, size_t at)
{
    if (at == 0 || low.compare(at, 3, "://") != 0 || !(std::isalnum(static_cast<unsigned char>(low[at - 1])) || has("+.-", low.substr(at - 1, 1))))
        return {at, at};
    const size_t colon = word_end(low, at + 3, "/:@");
    if (colon == at + 3 || colon == low.size() || low[colon] != ':')
        return {at, at};
    const size_t end = word_end(low, colon + 1, "/@");
    return end < low.size() && low[end] == '@' ? Place{colon + 1, end} : Place{at, at};
}

std::string hidden(const std::string &text, Place (*secret_at)(const std::string &, size_t))
{
    const std::string low = lowercase(text);
    std::string left;
    for (size_t at = 0; at < text.size();) {
        const auto [from, to] = secret_at(low, at);
        if (to > from) {
            left += text.substr(at, from - at) + "<redacted>";
            at = to;
        } else {
            left += text[at++];
        }
    }
    return left;
}

// A pipe to gzip. Ctrl-C is for the build, not for its log.
FILE *compressed(const Path &file)
{
    FILE *pipe = ::popen(("trap '' INT HUP TERM; exec gzip -c > " + quoted(file)).c_str(), "we");
    if (!pipe)
        fail("Cannot write " + file.string());
    return pipe;
}

FILE *opened(const Path &file)
{
    FILE *stream = std::fopen(file.c_str(), "we");
    if (!stream)
        fail("Cannot write " + file.string());
    return stream;
}

void put(FILE *file, const std::string &text)
{
    std::fwrite(text.data(), 1, text.size(), file);
}

std::string time_of_day()
{
    const std::time_t now = std::time(nullptr);
    std::tm parts = {};
    ::localtime_r(&now, &parts);
    char text[16];
    std::strftime(text, sizeof text, "%H:%M:%S ", &parts);
    return text;
}

std::string with_digits(double value, int digits)
{
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", digits, value);
    return text;
}

} // namespace

Json seconds(double value)
{
    Json number;
    number.kind = Json::Kind::number;
    number.text = with_digits(value, 3);
    return number;
}

std::string redacted(const std::string &text)
{
    return hidden(hidden(hidden(text, named_secret), bearer_secret), address_secret);
}

Logs::Logs(const Path &folder)
    : folder(folder), build(opened(replaced("build.log"))), errors(opened(replaced("error.log"))), verbose(compressed(replaced("verbose.log.gz"))),
      messages(opened(replaced("build_progress.pb")))
{
    replaced("build.trace.gz");
    std::setvbuf(build, nullptr, _IOLBF, 0);
    std::setvbuf(errors, nullptr, _IOLBF, 0);
}

Logs::~Logs()
{
    for (FILE *file : {build, errors, messages})
        std::fclose(file);
    ::pclose(verbose);
}

Path Logs::replaced(const std::string &name) const
{
    make_folders(folder);
    if (is_file(folder / name))
        fs::rename(folder / name, folder / (name + ".old"));
    return folder / name;
}

void Logs::line(const std::string &text)
{
    put(build, time_of_day() + text + '\n');
}

void Logs::detail(const std::string &text)
{
    put(verbose, time_of_day() + redacted(text) + '\n');
}

void Logs::problem(const std::string &text)
{
    const std::string safe = redacted(text);
    put(errors, safe.substr(0, safe.find_last_not_of('\n') + 1) + '\n');
}

void Logs::message(std::string_view from_ninja)
{
    std::string text;
    size_t length = from_ninja.size();
    for (; length >= 0x80; length >>= 7)
        text += char((length & 0x7f) | 0x80);
    text += char(length);
    put(messages, text += from_ninja);
}

void Logs::started(Action &action, const Counts &)
{
    detail("START " + std::to_string(action.id) + ' ' + action.description);
    if (!action.command.empty())
        detail("  command: " + action.command);
}

void Logs::finished(const Result &result, const Counts &counts)
{
    const Action &action = result.action;
    const std::string status = std::to_string(result.status);
    line(counts.text() + action.description + " (" + with_digits(result.seconds, 2) + "s)" + (result.status ? " FAILED status " + status : ""));
    detail("FINISH " + std::to_string(action.id) + " status=" + status + ' ' + with_digits(result.seconds, 3) + "s " + action.description);
    if (!result.output.empty())
        detail("  output:\n" + result.output);
    if (result.status) {
        failures.push_back(action.description);
        problem("FAILED: " + action.description);
        if (!action.command.empty())
            problem(action.command);
        if (!result.output.empty())
            problem(result.output);
    } else if (!strip(result.output).empty()) {
        problem("WARNINGS from " + action.description);
        problem(result.output);
    }
    times.emplace_back(result.seconds, Json::object({{"description", action.description}, {"seconds", seconds(result.seconds)}, {"status", result.status}}));
    // For chrome://tracing, in microseconds
    const Words outputs(action.outputs.begin(), action.outputs.begin() + long(std::min<size_t>(action.outputs.size(), 4)));
    trace.items.push_back(Json::object({{"name", action.description}, {"ph", "X"}, {"pid", 1}, {"tid", action.slot}, {"ts", action.begun * 1000},
                                        {"dur", long(result.seconds * 1000000)},
                                        {"args", Json::object({{"status", result.status}, {"outputs", outputs}})}}));
}

void Logs::said(Level level, const std::string &text)
{
    const char *const names[] = {"info", "warning", "error", "debug"};
    const std::string whole = std::string("ninja ") + names[int(level)] + ": " + text;
    line(whole);
    detail(whole);
    if (level == Level::warning || level == Level::error)
        problem(whole);
}

void Logs::close(Json metrics)
{
    FILE *file = compressed(folder / "build.trace.gz");
    put(file, Json::object({{"traceEvents", trace}, {"displayTimeUnit", "ms"}}).dump(0));
    ::pclose(file);
    std::stable_sort(times.begin(), times.end(), [](const auto &one, const auto &other) { return one.first > other.first; });
    times.resize(std::min<size_t>(times.size(), 20));
    Json slowest = Json::list();
    for (const auto &[time, entry] : times)
        slowest.items.push_back(entry);
    metrics["schema"] = 1;
    metrics["failed_actions"] = failures;
    metrics["slowest_actions"] = slowest;
    write_if_changed(folder / "build_metrics.json", metrics.dump(1, true) + '\n');
}
