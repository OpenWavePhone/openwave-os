// What Ninja reports while it builds (the messages of --frontend_file), and everyone who wants to know
#pragma once

#include "base.h"

#include <chrono>

using Clock = std::chrono::steady_clock;

struct Counts {
    long total = 0, finished = 0, running = 0, failed = 0;
    std::string text() const;                                                  // "[ 33% 1/3] "
};

// A command of the build that Ninja has started
struct Action {
    long id = 0;
    std::string description, command;
    Words outputs;
    bool console = false;                                                      // it writes to the terminal itself
    long begun = 0;                                                            // in Ninja's milliseconds
    Clock::time_point seen = Clock::now();
    size_t slot = 0;                                                           // the lowest number that no running action has
    bool shown = false;
};

struct Result {
    const Action &action;
    int status = 0;
    std::string output;
    double seconds = 0;
};

enum class Level { info, warning, error, debug };

class Watcher {
public:
    virtual ~Watcher() = default;
    virtual void started(Action &, const Counts &) {}
    virtual void finished(const Result &, const Counts &) {}
    virtual void said(Level, const std::string &) {}
};

// The part of Ninja's description before the label that GN adds, or else the command
std::string short_description(const std::string &description, const std::string &command);

class Progress {
public:
    explicit Progress(std::vector<Watcher *> watchers) : watchers(std::move(watchers)) {}
    void take(std::string_view message);                                       // fails if it can't be read
    void cancel(const std::string &reason);                                    // all running actions have failed
    Counts counts() const;

    bool begun = false, ended = false;

private:
    void begin(Action action);
    void finish(long id, int status, const std::string &output, std::optional<long> at);

    std::vector<Watcher *> watchers;
    std::map<long, Action> running;
    std::vector<bool> slots;
    long total = 0, done = 0, failed = 0;
};

// Cuts what comes out of the pipe into messages. Each has its length in front.
class Messages {
public:
    void add(std::string_view part, const std::function<void(std::string_view)> &take);    // fails if a length is wrong
    bool complete() const { return waiting.empty(); }

private:
    std::string waiting;
};
