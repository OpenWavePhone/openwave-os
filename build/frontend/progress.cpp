#include "progress.h"

#include <algorithm>
#include <cstdint>

namespace {

const size_t longest_message = size_t(256) << 20;

std::optional<uint64_t> number(std::string_view text, size_t &at)
{
    uint64_t value = 0;
    for (int shift = 0; at < text.size(); shift += 7) {
        const auto byte = static_cast<unsigned char>(text[at++]);
        if (shift > 63)
            fail("a number is too long");
        value |= uint64_t(byte & 0x7f) << shift;
        if (!(byte & 0x80))
            return value;
    }
    return std::nullopt;
}

struct Field {
    uint64_t name = 0, value = 0;
    std::string_view text;
    bool is_text = false;
};

// The fields of a protobuf message. Ninja's ones are described in src/frontend.proto.
std::vector<Field> fields_of(std::string_view message)
{
    std::vector<Field> fields;
    for (size_t at = 0; at < message.size();) {
        const auto key = number(message, at);
        if (!key)
            fail("it ends inside a number");
        Field field;
        field.name = *key >> 3;
        const auto kind = *key & 7;
        if (kind == 0 || kind == 2) {
            const auto value = number(message, at);
            if (!value)
                fail("it ends inside a number");
            field.value = *value;
            if (kind == 2) {
                if (*value > message.size() - at)
                    fail("a field is longer than the message");
                field.is_text = true;
                field.text = message.substr(at, *value);
                at += *value;
            }
        } else if (kind == 1 || kind == 5) {
            const size_t size = kind == 1 ? 8 : 4;
            if (size > message.size() - at)
                fail("it ends inside a number");
            at += size; // Ninja has no such fields
        } else {
            fail("it has an unknown kind of field");
        }
        fields.push_back(field);
    }
    return fields;
}

} // namespace

std::string Counts::text() const
{
    const long percent = total > 0 ? std::min(100L, finished * 100 / total) : 0;
    return "[" + std::string(percent < 10 ? 2 : percent < 100 ? 1 : 0, ' ') + std::to_string(percent) + "% " + std::to_string(finished) + "/"
        + std::to_string(total) + "] ";
}

std::string short_description(const std::string &description, const std::string &command)
{
    const std::string text = strip(description);
    if (text.empty())
        return cut(strip(command), "\n").first;
    const size_t label = text.find_last_of(" \t\n");
    if (label != std::string::npos && label > 0 && text[label] == ' ' && starts(text.substr(label + 1), "//"))
        return text.substr(0, label);
    return text;
}

Counts Progress::counts() const
{
    return {total, done, long(running.size()), failed};
}

void Progress::begin(Action action)
{
    action.slot = size_t(std::find(slots.begin(), slots.end(), false) - slots.begin());
    if (action.slot == slots.size())
        slots.push_back(false);
    slots[action.slot] = true;
    Action &kept = running[action.id] = std::move(action);
    for (Watcher *watcher : watchers)
        watcher->started(kept, counts());
}

void Progress::finish(long id, int status, const std::string &output, std::optional<long> at)
{
    const auto place = running.find(id);
    if (place == running.end())
        return;
    const Action action = std::move(place->second);
    running.erase(place);
    slots[action.slot] = false;
    ++done;
    failed += status != 0;
    const Result result{action, status, output, at ? double(std::max(0L, *at - action.begun)) / 1000 : 0};
    for (Watcher *watcher : watchers)
        watcher->finished(result, counts());
}

void Progress::cancel(const std::string &reason)
{
    while (!running.empty())
        finish(running.begin()->first, 1, reason, std::nullopt);
}

void Progress::take(std::string_view message)
{
    // All of it is read before any of it counts.
    std::vector<std::pair<uint64_t, std::vector<Field>>> events;
    for (const Field &event : fields_of(message))
        if (event.is_text && event.name >= 1 && event.name <= 6)
            events.emplace_back(event.name, fields_of(event.text));

    for (const auto &[kind, fields] : events) {
        const auto value = [&fields = fields](uint64_t name) {
            uint64_t found = 0;
            for (const Field &field : fields)
                if (field.name == name && !field.is_text)
                    found = field.value;
            return found;
        };
        const auto text = [&fields = fields](uint64_t name) {
            std::string found;
            for (const Field &field : fields)
                if (field.name == name && field.is_text)
                    found = field.text;
            return found;
        };
        switch (kind) {
        case 1: total = long(value(1)); break;
        case 2: begun = true; break;
        case 3: ended = true; break;
        case 4: {
            Action action;
            action.id = long(value(1));
            action.begun = long(value(2));
            action.command = text(6);
            action.console = value(7);
            action.description = short_description(text(5), action.command);
            for (const Field &field : fields)
                if (field.name == 4 && field.is_text)
                    action.outputs.emplace_back(field.text);
            if (action.outputs.size() == 1 && Path(action.outputs[0]).filename() == "build.ninja.stamp")
                action.description = "GN: " + action.description;
            begin(std::move(action));
            break;
        }
        case 5: {
            const uint64_t status = value(3); // with its sign in the lowest bit
            finish(long(value(1)), int(int64_t(status >> 1) ^ -int64_t(status & 1)), text(4), long(value(2)));
            break;
        }
        case 6: {
            const uint64_t level = value(1);
            for (Watcher *watcher : watchers)
                watcher->said(level <= 3 ? Level(level) : Level::info, text(2));
            break;
        }
        }
    }
}

void Messages::add(std::string_view part, const std::function<void(std::string_view)> &take)
{
    waiting += part;
    size_t at = 0;
    for (;;) {
        size_t text = at;
        const auto length = number(std::string_view(waiting).substr(0, std::min(waiting.size(), at + 5)), text);
        if (!length && waiting.size() - at >= 5)
            fail("the length of a message is wrong");
        if (length && *length > longest_message)
            fail("a message of " + std::to_string(*length) + " bytes is too long");
        if (!length || waiting.size() - text < *length)
            break;
        take(std::string_view(waiting).substr(text, *length));
        at = text + *length;
    }
    waiting.erase(0, at);
}
