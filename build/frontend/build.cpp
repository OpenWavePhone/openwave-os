// "openwave-tool build", which ./build-openwave starts: looks for changes in the source, starts GN if the build files have to
// be made again, and then Ninja, and shows what it does
#include "commands.h"
#include "digest.h"
#include "display.h"
#include "logs.h"
#include "scan.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

const char *const usage = R"(Usage: ./build-openwave [OPTIONS] [TARGET...]
  -C, --build-dir FOLDER   GN's output folder (default: $OPENWAVE_BUILD_DIR or out/openwave-x86_64)
  -j N, -k N, -n           for Ninja: how many commands at once, how many may fail, and only show them
  --verbose                show commands instead of descriptions
  --quiet                  show only problems
  --no-color
  --no-interactive         a line for every command, also on a terminal
  --rescan                 look through the whole source again
  --force-gn               start GN in any case
  --scan-only              only look through the source
  --gn FILE, --ninja FILE  (default: $OPENWAVE_GN, $OPENWAVE_NINJA or the ones in out/)
  --accept-full-rebuild    use a folder that was built with a newer Ninja, and build everything again
  --root FOLDER, --out-dir FOLDER)";

// -jN and -j N are --jobs=N
Words with_long_names(const Words &given)
{
    const std::map<char, std::string> names = {{'C', "--build-dir"}, {'j', "--jobs"}, {'k', "--keep-going"}};
    Words words;
    for (size_t i = 0; i < given.size(); ++i) {
        const std::string &word = given[i];
        const auto name = word.size() > 1 && word[0] == '-' ? names.find(word[1]) : names.end();
        if (word == "-n")
            words.push_back("--dry-run");
        else if (name == names.end())
            words.push_back(word);
        else if (word.size() > 2)
            words.push_back(name->second + "=" + word.substr(2));
        else if (i + 1 < given.size())
            words.push_back(name->second + "=" + given[++i]);
        else
            throw WrongUsage(word + " needs a value\n" + usage);
    }
    return words;
}

// Signals

int signal_pipe[2] = {-1, -1};
volatile std::sig_atomic_t stop_signal = 0;

void note_signal(int number)
{
    const int before = errno;
    if (number == SIGINT || number == SIGTERM || number == SIGHUP)
        stop_signal = number;
    const char byte = char(number);
    [[maybe_unused]] const ssize_t count = ::write(signal_pipe[1], &byte, 1); // wakes up the loop
    errno = before;
}

// Programs that are started get the usual behaviour back, unlike with SIG_IGN.
void watch_signals()
{
    if (::pipe2(signal_pipe, O_CLOEXEC | O_NONBLOCK))
        fail("No pipe for signals");
    for (const int number : {SIGINT, SIGTERM, SIGHUP, SIGWINCH, SIGCHLD, SIGPIPE}) {
        struct sigaction action = {};
        action.sa_handler = note_signal;
        action.sa_flags = SA_RESTART;
        ::sigaction(number, &action, nullptr);
    }
}

struct Stopped {};

void check_for_stop()
{
    if (stop_signal)
        throw Stopped{};
}

// Files

// Empty if another build has it. The lock is held until this program ends.
bool lock(const Path &file)
{
    make_folders(file.parent_path());
    const int open = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (open < 0)
        fail("Cannot write " + file.string());
    return ::flock(open, LOCK_EX | LOCK_NB) == 0;
}

// Left by builds that were killed
void remove_old_pipes(const Path &out)
{
    for (const Path &pipe : files_like(out, ".ninja_fifo.*")) {
        const std::string owner = pipe.extension().string().substr(1);
        if (!is_number(owner) || owner == std::to_string(::getpid()) || !fs::exists("/proc/" + owner))
            remove_file(pipe);
    }
}

void show(std::string_view text)
{
    while (!text.empty()) {
        const ssize_t count = ::write(1, text.data(), text.size());
        if (count < 0 && errno != EINTR)
            return; // nobody reads it
        text.remove_prefix(size_t(std::max<ssize_t>(count, 0)));
    }
}

class Build {
public:
    explicit Build(Options &options)
        : source(real(options.value("--root", root()))), out(options.value("--out-dir", source / "out")),
          folder(tidy(source / options.value("--build-dir", variable("OPENWAVE_BUILD_DIR", "out/openwave-x86_64")))),
          key(sha256(folder.string()).substr(0, 12)), jobs(options.value("--jobs")), keep_going(options.value("--keep-going")),
          gn(options.value("--gn")), ninja(options.value("--ninja", variable("OPENWAVE_NINJA"))), only_show(options.flag("--dry-run")),
          plain(options.flag("--no-interactive")), rescan(options.flag("--rescan")), force_gn(options.flag("--force-gn")),
          scan_only(options.flag("--scan-only")), full_rebuild(options.flag("--accept-full-rebuild"))
    {
        look.verbose = options.flag("--verbose");
        look.quiet = options.flag("--quiet");
        look.color = !options.flag("--no-color") && variable("NO_COLOR").empty();
        targets = options.rest(0, 100000);
        for (const std::string &number : {jobs, keep_going})
            if (!number.empty() && !is_number(number))
                options.refuse(number + " is not a number");
    }

    int start()
    {
        int code = 1;
        try {
            code = steps();
        } catch (const Stopped &) {
        } catch (const std::exception &problem) {
            warn(std::string("error: ") + problem.what());
        }
        if (stop_signal)
            code = 128 + stop_signal;
        const std::string line = last_line(code);
        if (!scan_only)
            show("\n" + line + "\n");
        logs->line(line);
        metrics["total_seconds"] = seconds(since(begun));
        metrics["exit_status"] = code;
        metrics["build_dir"] = folder.string();
        logs->close(metrics);
        return code;
    }

private:
    static double since(Clock::time_point time) { return std::chrono::duration<double>(Clock::now() - time).count(); }

    void tell(const std::string &text)
    {
        show(text + "\n");
        logs->line(text);
    }

    void warn(const std::string &text)
    {
        std::fprintf(stderr, "%s\n", text.c_str());
        logs->problem(text);
        logs->line(text);
    }

    std::string last_line(int code) const
    {
        const long all = long(since(begun));
        char time[64];
        std::snprintf(time, sizeof time, "(%02ld:%02ld (mm:ss))", all / 60, all % 60);
        if (stop_signal)
            return std::string("#### build interrupted ") + time + " ####";
        if (code)
            return std::string("#### failed to build some targets ") + time + " ####";
        return (counts.total ? counts.text() : "") + "Build completed successfully " + time;
    }

    std::unique_ptr<Logs> open_logs() const
    {
        if (lock(out / "locks/logs.lock"))
            return std::make_unique<Logs>(out);
        const Path own = out / ("logs-" + key);
        show("Another build is writing the shared logs; this build logs to " + own.string() + "\n");
        return std::make_unique<Logs>(own);
    }

    int steps()
    {
        const auto found = scan();
        if (!found)
            return 1;
        if (scan_only) {
            tell(std::to_string(found->modules.size()) + " modules registered.");
            return 0;
        }
        if (!lock(out / "locks" / ("build-" + key + ".lock"))) {
            warn("error: another build-openwave is already building " + folder.string());
            return 1;
        }
        tell("Checking build configuration...");
        Generated generated(out, source, folder);
        if (generated.broken)
            warn("warning: discovery_state.json is corrupted; regenerating build files.");
        const Words reasons = generated.reasons(*found, force_gn);
        if (reasons.empty())
            tell("Build graph unchanged.");
        else if (!generate(reasons))
            return 1;
        else
            generated.save(*found);
        check_for_stop();
        const auto program = find_ninja();
        if (!program) {
            warn("error: AOSP Ninja was not found. Build it with: build/frontend/build-ninja.sh --fetch");
            return 1;
        }
        if (!is_ours(*program))
            return 1;
        if (!look.quiet)
            show("\n");
        return compile(*program);
    }

    std::optional<Found> scan()
    {
        tell("Scanning source directories...");
        const auto time = Clock::now();
        Found found = scan_source(source, out, rescan, [this] { tell("Checking repository state..."); });
        check_for_stop();
        metrics["scan_seconds"] = seconds(since(time));
        for (const std::string &text : found.warnings)
            warn("warning: " + text);
        for (const std::string &text : found.messages)
            tell(text);
        for (const std::string &text : found.log)
            logs->line("scan: " + text);
        for (const std::string &text : found.problems)
            warn("error: " + text);
        return found.problems.empty() ? std::optional(std::move(found)) : std::nullopt;
    }

    std::optional<Path> find_gn() const
    {
        const auto installed = find_program("gn");
        for (const Path &file : {Path(gn), Path(variable("OPENWAVE_GN")), source / "out/gn/gn", installed.value_or("")})
            if (!file.empty() && is_file(file) && may_run(file))
                return file;
        return std::nullopt;
    }

    bool generate(const Words &reasons)
    {
        const auto program = find_gn();
        if (!program) {
            warn("error: gn was not found; set OPENWAVE_GN or run build/bootstrap-gn.sh");
            return false;
        }
        if (one_of("module registry changed", reasons))
            tell("Updating module registry...");
        tell("Generating Ninja build files...");
        for (const std::string &reason : reasons)
            logs->line("gn regeneration reason: " + reason);
        const auto time = Clock::now();
        const Words words = {*program, "gen", "--root=" + source.string(), folder};
        const Said said = ask({.words = words, .folder = source});
        metrics["gn_seconds"] = seconds(since(time));
        logs->detail("gn: " + join(words, " "));
        logs->detail(said.output + said.errors);
        check_for_stop();
        if (said.code) {
            warn(strip(said.output + said.errors, "\n"));
            warn("error: gn gen failed with status " + std::to_string(said.code));
        }
        return said.code == 0;
    }

    static Json pinned_ninja()
    {
        const Json manifest = Json::parse(read(root() / "build/prebuilts/manifest.json"));
        const Json *sources = manifest.find("sources"), *entry = sources ? sources->find("ninja") : nullptr;
        if (!entry)
            fail("build/prebuilts/manifest.json doesn't name Ninja");
        return *entry;
    }

    std::optional<Path> find_ninja() const
    {
        const Path file = ninja.empty() ? source / pinned_ninja().word("install_dir") / "bin/ninja" : Path(ninja);
        if (!is_file(file) || !may_run(file))
            return std::nullopt;
        const Said help = ask({.words = {file, "--help"}});
        return has(help.output + help.errors, "frontend_file") ? std::optional(file) : std::nullopt;
    }

    // A newer Ninja writes its log in another way. Ours would take everything in the folder as changed.
    bool is_ours(const Path &program)
    {
        const Path log = folder / ".ninja_log";
        const std::string mark = "# ninja log v";
        const Json pinned = pinned_ninja();
        if (!is_file(log) || strip(ask({.words = {program, "--version"}}).output) != pinned.word("version"))
            return true;
        const std::string first = lines(beginning(log, 64) + "\n")[0];
        if (!starts(first, mark))
            return true;
        const Json *version = pinned.find("build_log_version");
        const long known = version ? version->number() : 5, found = std::strtol(first.c_str() + mark.size(), nullptr, 10);
        if (found <= known)
            return true;
        if (!full_rebuild) {
            warn("error: " + folder.string() + " was last built by a newer Ninja (build log v" + std::to_string(found) + "; AOSP Ninja writes v"
                 + std::to_string(known) + ").\nAOSP Ninja cannot compare those command hashes and would rebuild everything in it.\n"
                 "Pass --accept-full-rebuild to do that, or choose another directory with -C.");
            return false;
        }
        if (!only_show) {
            const Path kept = log.string() + ".v" + std::to_string(found);
            fs::rename(log, kept);
            tell("Kept the old build log as " + kept.string() + "; everything will be rebuilt.");
        }
        return true;
    }

    std::unique_ptr<Display> open_display() const
    {
        const auto size = [] { return size_of_terminal(1); };
        const std::string terminal = variable("TERM");
        if (plain || !variable("CI").empty() || terminal.empty() || terminal == "dumb" || !::isatty(1) || !size())
            return std::make_unique<PlainDisplay>(show, look);
        return std::make_unique<TerminalDisplay>(show, size, look);
    }

    int compile(const Path &program)
    {
        remove_old_pipes(out);
        const Path pipe = out / (".ninja_fifo." + std::to_string(::getpid()));
        if (::mkfifo(pipe.c_str(), 0600))
            fail("Cannot make " + pipe.string());
        const int from_ninja = ::open(pipe.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        int printed[2];
        if (from_ninja < 0 || ::pipe2(printed, O_CLOEXEC))
            fail("No pipe for Ninja");

        Words words = {program};
        if (!jobs.empty())
            words.push_back("-j" + jobs);
        if (!keep_going.empty())
            words.push_back("-k" + keep_going);
        if (only_show)
            words.push_back("-n");
        words.insert(words.end(), {"--frontend_file", pipe});
        words.insert(words.end(), targets.begin(), targets.end());
        logs->detail("ninja: " + join(words, " "));

        const auto display = open_display();
        Progress progress({display.get(), logs.get()});
        const auto time = Clock::now();
        const pid_t child = begin_program({.words = words, .folder = folder, .to = printed[1], .both = true, .with_us = true});
        ::close(printed[1]);
        Words problems;
        const int code = follow_ninja(child, from_ninja, printed[0], progress, *display, problems);
        ::close(from_ninja);
        ::close(printed[0]);
        remove_file(pipe);

        metrics["ninja_seconds"] = seconds(since(time));
        progress.cancel(code > 128 ? "ninja terminated by signal " + std::to_string(code - 128) : "ninja exited with actions still running");
        display->close();
        for (const std::string &problem : problems)
            warn(problem);
        if (!code && !stop_signal && progress.begun && !progress.ended)
            warn("warning: the frontend stream ended before Ninja reported the end of the build");
        counts = progress.counts();
        metrics["actions_total"] = counts.total;
        metrics["actions_finished"] = counts.finished;
        metrics["actions_failed"] = counts.failed;
        return code;
    }

    // Until Ninja has ended and everything that it wrote is read. Returns its exit code.
    int follow_ninja(pid_t child, int messages, int output, Progress &progress, Display &display, Words &problems)
    {
        struct pollfd waiting[] = {{messages, POLLIN, 0}, {output, POLLIN, 0}, {signal_pipe[0], POLLIN, 0}};
        Messages parts;
        std::string line, part(1 << 16, '\0');
        bool readable = true;
        long frames = 0;
        std::optional<int> code;
        std::optional<Clock::time_point> stopped, over;
        const auto passed = [](const std::optional<Clock::time_point> &time, double limit) { return time && since(*time) > limit; };

        while (!code || waiting[0].fd >= 0 || waiting[1].fd >= 0) {
            const int count = ::poll(waiting, 3, 200);
            if (count < 0 && errno != EINTR)
                fail("Cannot wait for Ninja");
            for (struct pollfd &each : waiting) {
                if (count <= 0 || !each.revents)
                    continue;
                const ssize_t size = ::read(each.fd, part.data(), part.size());
                if (size < 0 && (errno == EINTR || errno == EAGAIN))
                    continue;
                const std::string_view text(part.data(), size_t(std::max<ssize_t>(size, 0)));
                if (each.fd == signal_pipe[0]) {
                    if (has(text, std::string(1, char(SIGWINCH))))
                        display.resized();
                } else if (each.fd == output) {
                    line += text;
                    if (text.empty() && !line.empty())
                        line += '\n';
                    for (size_t end; (end = line.find('\n')) != std::string::npos; line.erase(0, end + 1)) {
                        logs->detail("ninja stdout: " + line.substr(0, end));
                        display.print(line.substr(0, end));
                    }
                } else if (readable) {
                    try {
                        parts.add(text, [&](std::string_view message) {
                            ++frames;
                            logs->message(message);
                            try {
                                progress.take(message);
                            } catch (const Failure &problem) {
                                problems.push_back(std::string("malformed frontend message skipped: ") + problem.what());
                            }
                        });
                        if (text.empty() && !parts.complete())
                            fail("stream ended inside a frame");
                    } catch (const Failure &problem) {
                        problems.push_back(std::string("ninja frontend stream: ") + problem.what());
                        readable = false; // but Ninja must be able to write on
                    }
                }
                if (text.empty())
                    each.fd = -1;
            }
            display.refresh();

            if (!code && (code = ended(child)))
                over = Clock::now();
            if (code) {
                // A program that Ninja has started may still have its output open, and Ninja may never have opened the pipe.
                if (passed(over, 0.5) && !frames)
                    waiting[0].fd = -1;
                if (passed(over, 5))
                    waiting[0].fd = waiting[1].fd = -1;
            } else if (stop_signal && !stopped) {
                ::kill(child, stop_signal == SIGINT ? SIGINT : SIGTERM);
                stopped = Clock::now();
            } else if (passed(stopped, 30)) {
                ::kill(child, SIGKILL);
            }
        }
        metrics["frames"] = frames;
        return *code;
    }

    const Clock::time_point begun = Clock::now();
    const Path source, out, folder;                                            // FOLDER is GN's output folder
    const std::string key, jobs, keep_going, gn, ninja;
    const bool only_show, plain, rescan, force_gn, scan_only, full_rebuild;
    Look look;
    Words targets;
    Counts counts;
    Json metrics = Json::object({{"scan_seconds", seconds(0)}, {"gn_seconds", seconds(0)}, {"ninja_seconds", seconds(0)}});
    const std::unique_ptr<Logs> logs = open_logs();
};

} // namespace

int build_command(const Words &words)
{
    Options options(with_long_names(words), usage);
    watch_signals();
    return Build(options).start();
}
