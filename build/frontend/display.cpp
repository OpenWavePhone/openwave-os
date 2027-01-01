#include "display.h"

#include <algorithm>

#include <sys/ioctl.h>

namespace {

const char *const plain = "\x1b[0m", *const bold = "\x1b[1m", *const red = "\x1b[31m", *const yellow = "\x1b[33m";

std::string first_line(const std::string &text)
{
    return cut(text, "\n").first;
}

std::string without_line_end(const std::string &text)
{
    return text.substr(0, text.find_last_not_of('\n') + 1);
}

std::string shortened(const std::string &text, int width)
{
    size_t at = 0;
    for (int left = std::max(width, 0); at < text.size(); ++at)
        if ((text[at] & 0xc0) != 0x80 && left-- == 0) // not the middle of a character
            break;
    return text.substr(0, at);
}

std::string place(int row)
{
    return "\x1b[" + std::to_string(row) + ";1H";
}

std::string failure(const Result &result)
{
    std::string text = "FAILED: " + result.action.description;
    if (!result.action.command.empty())
        text += '\n' + result.action.command;
    if (!result.output.empty())
        text += '\n' + without_line_end(result.output);
    return text;
}

} // namespace

std::string without_escapes(const std::string &text)
{
    std::string left;
    for (size_t at = 0; at < text.size();) {
        if (text[at] != '\x1b' || at + 1 == text.size()) {
            left += text[at++];
            continue;
        }
        const char kind = text[at + 1];
        size_t end = at + 2;
        if (kind == '[') {
            while (end < text.size() && text[end] >= 0x20 && text[end] < 0x40)
                ++end;
            at = std::min(end + 1, text.size());
        } else if (kind == ']') { // until a bell or ESC backslash
            while (end < text.size() && text[end] != '\a' && text[end] != '\x1b')
                ++end;
            at = std::min(end + (end < text.size() && text[end] == '\x1b' ? 2 : 1), text.size());
        } else {
            at = kind >= 0x40 && kind < 0x60 ? end : at + 1;
        }
    }
    return left;
}

std::optional<TerminalDisplay::Size> size_of_terminal(int file)
{
    struct winsize size = {};
    if (::ioctl(file, TIOCGWINSZ, &size) || !size.ws_col || !size.ws_row)
        return std::nullopt;
    return TerminalDisplay::Size{size.ws_col, size.ws_row};
}

std::string Display::line_of(const Action &action) const
{
    return look.verbose && !action.command.empty() ? action.command : action.description;
}

void Display::said(Level level, const std::string &text)
{
    if (level == Level::info && !look.quiet)
        print("ninja: " + text);
    else if (level == Level::warning || level == Level::error)
        print(std::string("ninja: ") + (level == Level::warning ? "warning: " : "error: ") + text);
}

// PlainDisplay

void PlainDisplay::print(const std::string &text)
{
    write(without_line_end(without_escapes(text)) + "\n");
}

void PlainDisplay::started(Action &action, const Counts &counts)
{
    // What it writes comes before it is done.
    if (action.console && !look.quiet) {
        print(counts.text() + first_line(line_of(action)));
        action.shown = true;
    }
}

void PlainDisplay::finished(const Result &result, const Counts &counts)
{
    if (result.status) {
        print(failure(result));
        return;
    }
    if (!look.quiet && !result.action.shown)
        print(counts.text() + line_of(result.action));
    if (!strip(result.output).empty())
        print(result.output);
}

// TerminalDisplay

TerminalDisplay::TerminalDisplay(std::function<void(std::string_view)> write, std::function<std::optional<Size>()> size, Look look)
    : Display(std::move(write), look), size(std::move(size)), now(this->size().value_or(Size{80, 24}))
{
    choose_pinned();
    this->write(std::string(size_t(pinned), '\n') + "\x1b[?25l"); // without the cursor
    draw();
}

void TerminalDisplay::choose_pinned()
{
    pinned = std::max(1, std::min(std::clamp(now.rows / 4, 2, 10), now.rows - 1));
}

void TerminalDisplay::draw()
{
    using std::chrono::duration_cast, std::chrono::milliseconds;
    drawn = Clock::now();
    changed = false;
    const int scrolling = now.rows - pinned;
    std::string text = "\x1b[1;" + std::to_string(scrolling) + "r"; // only these lines scroll
    for (int line = 0; line < pinned; ++line) {
        text += place(scrolling + 1 + line);
        if (line == 0) {
            const std::string shown = shortened(progress, now.columns);
            text += look.color && !shown.empty() ? bold + shown + plain : shown;
        } else if (size_t(line) <= running.size()) {
            const Running &action = running[size_t(line) - 1];
            const long seconds = (duration_cast<milliseconds>(drawn - action.seen).count() + 500) / 1000;
            char time[32];
            std::snprintf(time, sizeof time, "[%2ld:%02ld ]", seconds / 60, seconds % 60);
            const std::string rest = ' ' + shortened(action.line, now.columns - int(std::string_view(time).size()) - 1);
            if (look.color && seconds >= 30)
                text += std::string(seconds >= 60 ? red : yellow) + bold + time + plain + rest;
            else
                text += time + rest;
        }
        text += "\x1b[K";
    }
    write(text + place(scrolling));
}

void TerminalDisplay::refresh()
{
    const auto second = [](Clock::time_point time) { return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()); };
    if (!closed && (changed || second(Clock::now()) != second(drawn)))
        draw();
}

void TerminalDisplay::resized()
{
    const auto found = size();
    if (closed || !found)
        return;
    const int before = now.rows - pinned;
    now = *found;
    choose_pinned();
    const int lost = before - (now.rows - pinned);
    if (lost > 0)
        write("\x1b[" + std::to_string(std::min(lost, pinned)) + "S");
    draw();
}

// The line stays open. The next text ends it, so that no empty line is above the pinned ones.
void TerminalDisplay::print(const std::string &text)
{
    write((line_open ? "\n" : "") + without_line_end(look.color ? text : without_escapes(text)));
    line_open = true;
}

void TerminalDisplay::show(const std::string &line, const Counts &counts)
{
    if (!look.quiet) {
        progress = first_line(counts.text() + line);
        progress_printed = false;
    }
    if (Clock::now() - drawn >= std::chrono::milliseconds(100))
        draw();
    else
        changed = true;
}

void TerminalDisplay::started(Action &action, const Counts &counts)
{
    running.push_back({action.id, first_line(line_of(action)), action.seen});
    show(line_of(action), counts);
}

void TerminalDisplay::finished(const Result &result, const Counts &counts)
{
    std::erase_if(running, [&](const Running &each) { return each.id == result.action.id; });
    show(line_of(result.action), counts);
    if (result.status) {
        has_failed = true;
        print(failure(result));
    } else if (!strip(result.output).empty()) {
        // After a failure this would only move it out of sight.
        if (has_failed) {
            ++after_failure;
            return;
        }
        if (!look.quiet) {
            print(progress);
            progress_printed = true;
        }
        print(result.output);
    }
}

void TerminalDisplay::close()
{
    if (closed)
        return;
    if (after_failure)
        print(std::to_string(after_failure) + (after_failure == 1 ? " action" : " actions")
              + " completed after the action that failed. See verbose.log.gz for their output.");
    const std::string last = progress_printed ? "" : progress;
    progress.clear();
    running.clear();
    draw();
    write("\x1b[r" + place(now.rows - pinned + line_open) + (last.empty() ? "" : shortened(last, now.columns) + "\n") + "\x1b[?25h");
    closed = true;
}
