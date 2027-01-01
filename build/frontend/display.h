// How a build looks on the terminal, or in a file
#pragma once

#include "progress.h"

#include <memory>

struct Look {
    bool verbose = false;                                                      // commands instead of descriptions
    bool quiet = false;                                                        // only problems
    bool color = true;
};

class Display : public Watcher {
public:
    explicit Display(std::function<void(std::string_view)> write, Look look) : write(std::move(write)), look(look) {}
    virtual void print(const std::string &text) = 0;                           // something that Ninja or a console action wrote
    virtual void refresh() {}                                                  // a few times a second
    virtual void resized() {}
    virtual void close() {}
    void said(Level level, const std::string &text) override;

protected:
    std::string line_of(const Action &action) const;
    const std::function<void(std::string_view)> write;
    const Look look;
};

// A line for every action that is done
class PlainDisplay : public Display {
public:
    using Display::Display;
    void started(Action &action, const Counts &counts) override;
    void finished(const Result &result, const Counts &counts) override;
    void print(const std::string &text) override;
};

// The way Android's build does it: the last lines of the terminal stay where they are and show the progress and what is running.
// Everything else scrolls above them.
class TerminalDisplay : public Display {
public:
    struct Size {
        int columns, rows;
    };
    TerminalDisplay(std::function<void(std::string_view)> write, std::function<std::optional<Size>()> size, Look look);
    void started(Action &action, const Counts &counts) override;
    void finished(const Result &result, const Counts &counts) override;
    void print(const std::string &text) override;
    void refresh() override;
    void resized() override;
    void close() override;
    void draw();

    int pinned = 0;                                                            // the number of lines that stay

private:
    void choose_pinned();
    void show(const std::string &line, const Counts &counts);

    const std::function<std::optional<Size>()> size;
    Size now;
    struct Running {
        long id;
        std::string line;
        Clock::time_point seen;
    };
    std::vector<Running> running;
    std::string progress;
    bool progress_printed = false, line_open = false, changed = false, closed = false, has_failed = false;
    long after_failure = 0;
    Clock::time_point drawn;
};

std::optional<TerminalDisplay::Size> size_of_terminal(int file);
std::string without_escapes(const std::string &text);
