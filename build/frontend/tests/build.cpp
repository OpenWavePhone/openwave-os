// Tests for build.cpp: they start ./build-openwave in a small project, with the real GN and Android's Ninja.
// OPENWAVE_GN and OPENWAVE_NINJA name them if they aren't in out/.
#include "../progress.h"
#include "json.h"
#include "ninja_says.h"
#include "screen.h"
#include "tree.h"

#include <cerrno>
#include <csignal>
#include <chrono>

#include <poll.h>
#include <pty.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

Path program(const char *name, const char *otherwise)
{
    const Path file = variable(name, root() / otherwise);
    if (!is_file(file))
        throw Skipped{"needs " + std::string(otherwise)};
    return file;
}

// Waits until it is true, and tells whether it is
bool soon(const std::function<bool()> &is_true, double limit = 20)
{
    for (const auto end = Clock::now() + std::chrono::duration<double>(limit); Clock::now() < end; ::usleep(20000))
        if (is_true())
            return true;
    return is_true();
}

struct Project : Tree {
    explicit Project(bool with_git = true) : Tree(with_git)
    {
        needs({"cc", "c++", "ar", "gzip"});
    }

    // Without --no-interactive
    Words bare(const Words &more, const std::string &build = "out/b") const
    {
        Words words = {root() / "build-openwave", "--root", source, "-C", build};
        words.insert(words.end(), more.begin(), more.end());
        return words;
    }
    Command command(Words more = {}, const std::string &build = "out/b") const
    {
        more.push_back("--no-interactive");
        return {.words = bare(more, build), .with = with, .without = {"CI", "NO_COLOR", "OPENWAVE_BUILD_DIR"}};
    }
    Said build(const Words &more = {}) const { return ask(command(more)); }
    std::string log(const std::string &name = "build.log") const { return read(out / name); }

    // In a program of its own. What it prints goes to a file.
    pid_t start(const Words &more = {}, const std::string &build = "out/b") const
    {
        Command each = command(more, build);
        each.output = printed(build);
        each.both = true;
        return begin_program(each);
    }
    Path printed(const std::string &build = "out/b") const { return folder.path / (Path(build).filename().string() + ".txt"); }

    // The programs that work in this project, other than build-openwave itself
    Words running() const
    {
        Words all;
        for (const std::string &name : names_in("/proc")) {
            std::error_code problem;
            if (!is_number(name) || !below(fs::read_symlink("/proc/" + name + "/cwd", problem), source) || problem)
                continue;
            try {
                all.push_back(strip(replace(read("/proc/" + name + "/cmdline"), std::string_view("\0", 1), " ")));
            } catch (const std::exception &) {
                // it has just ended
            }
        }
        return all;
    }
    bool sleeps() const
    {
        for (const std::string &each : running())
            if (has(each, "sleep.sh"))
                return true;
        return false;
    }

    void add_slow_module(const std::string &time) const
    {
        put("slow/sleep.sh", "sleep \"$1\"\necho done > \"$2\"\n");
        put("slow/BUILD.gn", R"(openwave_module("slow") {
  deps = [ ":sleeper" ]
}

action("sleeper") {
  mnemonic = "target Sleep: sleeper"
  script = "sleep.sh"
  outputs = [ "$target_gen_dir/sleeper.stamp" ]
  args = [ ")" + time + R"(", rebase_path(outputs[0], root_build_dir) ]
}
)");
    }
    void add_loud_module() const
    {
        add("BUILD.gn", "\npool(\"console\") {\n  depth = 1\n}\n");
        put("loud/loud.sh", "for number in {0..11}; do echo \"line $number\"; sleep 0.1; done\necho done > \"$1\"\n");
        put("loud/BUILD.gn", R"gn(openwave_module("loud") {
  deps = [ ":louder" ]
}

action("louder") {
  mnemonic = "target Console: loud job"
  script = "loud.sh"
  pool = "//:console($default_toolchain)"
  outputs = [ "$target_gen_dir/louder.stamp" ]
  args = [ rebase_path(outputs[0], root_build_dir) ]
}
)gn");
    }

    const Path gn = program("OPENWAVE_GN", "out/gn/gn"), ninja = program("OPENWAVE_NINJA", "out/frontend/aosp-ninja/bin/ninja");
    std::map<std::string, std::string> with = {{"OPENWAVE_GN", gn}, {"OPENWAVE_NINJA", ninja}, {"TERM", "xterm"}};
};

int code_after(pid_t child, double limit = 30)
{
    std::optional<int> code;
    if (!soon([&] { return (code = ended(child)).has_value(); }, limit)) {
        ::kill(child, SIGKILL);
        fail("build-openwave didn't end");
    }
    return *code;
}

// On a terminal of its own. WATCH is called after everything it writes, and a few times a second.
struct OnTerminal {
    OnTerminal(const Project &project, const Words &more, const std::function<void(pid_t, const Screen &)> &watch = {})
    {
        struct winsize size = {24, 80, 0, 0};
        int ours, theirs;
        if (::openpty(&ours, &theirs, nullptr, nullptr, &size))
            throw Skipped{"needs a pseudo terminal"};
        const pid_t child = begin_program({.words = project.bare(more), .with = project.with, .without = {"CI", "NO_COLOR"}, .to = theirs, .both = true});
        ::close(theirs);
        std::string part(1 << 16, '\0');
        for (const auto end = Clock::now() + std::chrono::seconds(60); Clock::now() < end;) {
            struct pollfd waiting = {ours, POLLIN, 0};
            ::poll(&waiting, 1, 200);
            if (waiting.revents) {
                const ssize_t count = ::read(ours, part.data(), part.size());
                if (count <= 0)
                    break; // the last program that had it open has ended
                written += part.substr(0, size_t(count));
                screen.feed(part.substr(0, size_t(count)));
            }
            if (watch)
                watch(child, screen);
        }
        ::close(ours);
        code = code_after(child);
    }

    Screen screen{80, 24};
    std::string written;
    int code = -1;
};

// The texts follow each other
bool in_order(const std::string &text, const Words &parts)
{
    size_t at = 0;
    for (const std::string &part : parts) {
        at = text.find(part, at);
        if (at == std::string::npos)
            return false;
        at += part.size();
    }
    return true;
}

const std::string started_gn = "Generating Ninja build files...", unchanged = "Build graph unchanged.", no_work = "ninja: no work to do.";

} // namespace

TEST(build_makes_only_what_has_changed)
{
    Project project;
    const Said first = project.build({"-j2"});
    SAME(first.errors, "");
    SAME(first.code, 0);
    CHECK(in_order(first.output, {"Scanning source directories...", "Checking repository state...", "Checking build configuration...", started_gn,
                                  "[ 33% 1/3] host C: appexe\n", "[100% 3/3] host Executable: appexe\n", "\n[100% 3/3] Build completed successfully (00:"}));

    const Said second = project.build();
    SAME(second.code, 0);
    CHECK(in_order(second.output, {unchanged, no_work, "\nBuild completed successfully (00:"}) && !has(second.output, started_gn));

    project.put("app/main.c", "#include \"util.h\"\nint main(void) { return util() + 0; }\n");
    const Said third = project.build();
    SAME(third.code, 0);
    CHECK(in_order(third.output, {unchanged, "[ 50% 1/2] host C: appexe", "[100% 2/2] host Executable: appexe"}) && !has(third.output, started_gn));

    project.put("app/util.h", "int util(void);\nint unused_extra(void);\n");
    const Said fourth = project.build();
    SAME(fourth.code, 0);
    CHECK(has(fourth.output, "[100% 3/3] host Executable: appexe") && !has(fourth.output, started_gn));

    project.add("app/BUILD.gn", "\ngroup(\"extra_group\") {\n}\n");
    const Said fifth = project.build();
    SAME(fifth.code, 0);
    CHECK(in_order(fifth.output, {started_gn, no_work}));
}

TEST(build_takes_new_moved_and_removed_modules)
{
    Project project;
    project.build();
    project.put("system/services/example/BUILD.gn", "openwave_module(\"example\") {\n}\n");
    const Said added = project.build();
    SAME(added.code, 0);
    CHECK(in_order(added.output, {"Discovered new module: system/services/example\n", "Updating module registry...\n", started_gn}));
    CHECK(has(ask({.words = {project.gn, "desc", "--root=" + project.source.string(), project.out / "b", "//modules:modules", "deps"}}).output,
              "//system/services/example:example"));
    fs::rename(project.source / "system", project.source / "new");
    CHECK(in_order(project.build().output, {"Module relocated: //system/services/example:example -> //new/services/example:example", started_gn}));
    remove_tree(project.source / "new");
    const Said removed = project.build();
    SAME(removed.code, 0);
    CHECK(has(removed.output, "Module removed: //new/services/example:example"));
}

TEST(build_warns_of_files_that_no_build_file_names)
{
    Project project;
    project.build();
    project.put("app/untracked.c", "int untracked(void) { return 3; }\n");
    const Said said = project.build();
    SAME(said.code, 0);
    SAME(said.errors, "warning: New file app/untracked.c is not declared by app/BUILD.gn\n");
    remove_file(project.source / "app/util.c");
    const Said missing = project.build();
    SAME(missing.code, 1);
    CHECK(has(missing.errors, "still lists it") && !has(missing.output, "Checking build configuration"));
}

TEST(build_reports_every_action_of_a_parallel_build)
{
    Project project;
    std::string names;
    for (int i = 0; i < 6; ++i) {
        const std::string number = std::to_string(i);
        project.put("app/extra" + number + ".c", "int extra" + number + "(void) { return " + number + "; }\n");
        names += ", \"extra" + number + ".c\"";
    }
    project.change("app/BUILD.gn", "\"util.c\" ]", "\"util.c\"" + names + " ]");
    const Said said = project.build({"-j", "6"});
    SAME(said.code, 0);
    CHECK(has(said.output, "[100% 9/9] host Executable: appexe"));
    SAME(Json::parse(project.log("build_metrics.json")).find("actions_finished")->number(), 9);
}

TEST(build_works_without_git)
{
    Project project(false);
    const Said first = project.build();
    SAME(first.errors, "");
    SAME(first.code, 0);
    project.put("app/main.c", "int main(void) { return 0; }\n");
    const Said second = project.build();
    CHECK(in_order(second.output, {unchanged, "host C: appexe"}));
}

TEST(build_reports_a_compile_error)
{
    Project project;
    project.put("broken/BUILD.gn", "openwave_module(\"broken\") {\n  deps = [ \":brokenexe\" ]\n}\n\nexecutable(\"brokenexe\") {\n  sources = [ \"bad.c\" ]\n}\n");
    project.put("broken/bad.c", "int main(void) { return missing_symbol_here(; }\n");
    const Said said = project.build({"-j2", "-k0"});
    SAME(said.code, 1);
    CHECK(in_order(said.output, {"FAILED: host C: brokenexe\n", "bad.c", "\n#### failed to build some targets (00:"}));
    CHECK(has(said.output, "host Executable: appexe")); // -k0: the others are made in spite of it
    CHECK(has(project.log("error.log"), "FAILED: host C: brokenexe"));
    CHECK(has(ask({.words = {"gzip", "-dc", project.out / "verbose.log.gz"}}).output, "  command: "));
    SAME(Json::parse(project.log("build_metrics.json")).find("exit_status")->number(), 1);
}

TEST(build_ends_when_gn_finds_a_mistake)
{
    Project project;
    project.build();
    project.change("app/BUILD.gn", "deps = [ \":appexe\" ]", "deps = [ \":appexe\", \"//does/not:exist\" ]");
    for (int i = 0; i < 2; ++i) {
        const Said said = project.build();
        SAME(said.code, 1);
        CHECK(has(said.errors, "//does/not") && has(said.errors, "error: gn gen failed with status 1\n"));
        CHECK(has(said.output, "#### failed to build some targets"));
    }
    project.put("dup/BUILD.gn", "openwave_module(\"d\") {\n}\nopenwave_module(\"d\") {\n}\n");
    const Said twice = project.build();
    SAME(twice.code, 1);
    CHECK(has(twice.errors, "Duplicate module registration: //dup:d") && !has(twice.output, started_gn));
}

TEST(build_survives_broken_files_of_the_last_build)
{
    Project project;
    project.build();
    for (const char *name : {"scan_cache.json", "source_inventory.json", "repository_inventory.json", "source_files.json", "discovery_state.json"})
        put(project.out / "discovery" / name, std::string("\0garbage", 8));
    const Said said = project.build();
    SAME(said.code, 0);
    CHECK(has(said.errors, "warning: discovery_state.json is corrupted; regenerating build files.") && has(said.output, started_gn));
    CHECK(has(project.build().output, unchanged));
}

TEST(build_writes_its_logs)
{
    Project project;
    const Said said = project.build();
    CHECK(!has(said.output, "\x1b") && !has(said.output, "\r"));
    CHECK(has(project.log(), "Scanning source directories...") && has(project.log(), "Build completed successfully"));
    SAME(project.log("error.log"), "");
    const Json metrics = Json::parse(project.log("build_metrics.json"));
    for (const char *name : {"scan_seconds", "gn_seconds", "ninja_seconds", "total_seconds", "exit_status", "schema", "frames"})
        CHECK(metrics.find(name));
    SAME(Json::parse(ask({.words = {"gzip", "-dc", project.out / "build.trace.gz"}}).output).find("traceEvents")->items.size(), 3);
}

TEST(build_has_options_for_what_it_shows)
{
    Project project;
    const Said scan = project.build({"--scan-only"});
    SAME(scan.output, "Scanning source directories...\nChecking repository state...\n1 modules registered.\n");
    CHECK(!is_folder(project.out / "b"));
    const Said quiet = project.build({"--quiet"});
    CHECK(!has(quiet.output, "host C") && has(quiet.output, "Build completed successfully"));
    project.put("app/main.c", "int main(void) { return 0; }\n");
    const Said verbose = project.build({"--verbose"});
    CHECK(has(verbose.output, "[ 50% 1/2] ") && has(verbose.output, "/app/main.c"));
    project.put("app/main.c", "int main(void) { return 1; }\n");
    for (int i = 0; i < 2; ++i)
        CHECK(has(project.build({"-n"}).output, "host C: appexe")); // it was only shown
    SAME(project.build({"app/nothing"}).code, 1);
    const Said gn = project.build({"--force-gn"});
    CHECK(has(gn.output, started_gn));
    const Said wrong = project.build({"-j", "many"});
    CHECK(wrong.code && has(wrong.errors, "many is not a number") && has(wrong.errors, "Usage: ./build-openwave"));
}

TEST(build_has_no_escape_sequences_on_a_build_server)
{
    Project project;
    project.put("app/main.c", "#warning look here\n#include \"util.h\"\nint main(void) { return util(); }\n");
    project.change("gnlib/clang_toolchain.gni", "{{cflags_c}} -c", "{{cflags_c}} -fdiagnostics-color=always -c");
    Project &on_server = project;
    on_server.with["CI"] = "1";
    const Said said = ask({.words = on_server.bare({}), .with = on_server.with});
    SAME(said.code, 0);
    CHECK(has(said.output, "look here") && !has(said.output, "\x1b"));
}

TEST(build_needs_the_ninja_of_android)
{
    Project project;
    for (const std::string &ninja : {std::string("/nonexistent"), std::string("/bin/true")}) {
        project.with["OPENWAVE_NINJA"] = ninja;
        const Said said = project.build();
        SAME(said.code, 1);
        CHECK(has(said.errors, "build/frontend/build-ninja.sh --fetch"));
        CHECK(!is_file(project.out / "b/.ninja_log"));
    }
}

TEST(build_names_the_step_when_ninja_starts_gn_itself)
{
    Project project;
    project.build();
    remove_file(project.out / "b/build.ninja.stamp");
    const Said said = project.build();
    SAME(said.code, 0);
    CHECK(has(said.output, "GN: Regenerating ninja files"));
}

TEST(build_asks_before_it_builds_everything_again_for_a_newer_ninja)
{
    Project project;
    project.build();
    const Path log = project.out / "b/.ninja_log";
    const std::string newer = replace(read(log), "# ninja log v5", "# ninja log v7");
    CHECK(newer != read(log));
    write(log, newer);
    const Said refused = project.build();
    SAME(refused.code, 1);
    CHECK(has(refused.errors, "--accept-full-rebuild"));
    SAME(project.build({"--accept-full-rebuild", "-n"}).code, 0);
    SAME(read(log), newer);
    const Said accepted = project.build({"--accept-full-rebuild"});
    SAME(accepted.code, 0);
    CHECK(in_order(accepted.output, {"Kept the old build log as ", "host Executable: appexe"}));
    SAME(read(log.string() + ".v7"), newer);
    CHECK(starts(read(log), "# ninja log v5"));
}

TEST(build_can_run_in_two_folders_at_the_same_time)
{
    Project project;
    project.add_slow_module("1.5");
    const pid_t one = project.start(), other = project.start({}, "out/c");
    for (const auto &[child, build] : {std::pair(one, "out/b"), std::pair(other, "out/c")}) {
        const int code = code_after(child);
        const std::string text = read(project.printed(build));
        if (code || !has(text, "Build completed successfully"))
            fail(text);
    }
    CHECK(has(read(project.printed()) + read(project.printed("out/c")), "Another build is writing the shared logs; this build logs to "));
    SAME(files_like(project.out, ".ninja_fifo.*").size(), 0);
}

TEST(build_refuses_a_folder_that_is_being_built)
{
    Project project;
    project.add_slow_module("3");
    const pid_t first = project.start();
    CHECK(soon([&] { return project.sleeps(); }));
    const Said second = project.build();
    SAME(second.code, 1);
    CHECK(has(second.errors, "already building"));
    SAME(code_after(first), 0);
}

TEST(build_ends_with_all_its_programs_on_a_signal)
{
    for (const int number : {SIGTERM, SIGHUP, SIGINT}) {
        Project project;
        project.add_slow_module("55");
        const pid_t child = project.start({"-j2"});
        CHECK(soon([&] { return project.sleeps(); }));
        ::kill(child, number);
        SAME(code_after(child, 10), 128 + number);
        CHECK(soon([&] { return project.running().empty(); }, 5));
        CHECK(has(read(project.printed()), "#### build interrupted (00:"));
        SAME(files_like(project.out, ".ninja_fifo.*").size(), 0);
    }
}

TEST(build_leaves_no_programs_when_it_is_killed)
{
    Project project;
    project.add_slow_module("55");
    const pid_t child = project.start({"-j2"});
    CHECK(soon([&] { return project.sleeps(); }));
    ::kill(child, SIGKILL);
    code_after(child);
    CHECK(soon([&] { return project.running().empty(); }, 10));
    SAME(files_like(project.out, ".ninja_fifo.*").size(), 1);
    project.add_slow_module("0");
    SAME(project.build().code, 0);
    SAME(files_like(project.out, ".ninja_fifo.*").size(), 0);
}

TEST(build_keeps_the_progress_in_place_on_a_terminal)
{
    Project project;
    const OnTerminal seen(project, {"-j2"});
    SAME(seen.code, 0);
    CHECK(has(seen.written, "\x1b[?25l") && seen.screen.cursor);
    CHECK(has(seen.screen.text(), "[100% 3/3] host Executable: appexe\n\n[100% 3/3] Build completed successfully (00:"));
    SAME(seen.screen.bottom, 23);
}

TEST(build_shows_what_a_console_action_writes_above_the_progress)
{
    Project project;
    project.add_loud_module();
    std::string during;
    const OnTerminal seen(project, {"-j2"}, [&](pid_t, const Screen &screen) {
        if (during.empty() && has(screen.text(), "line 6\n"))
            during = screen.text();
    });
    SAME(seen.code, 0);
    CHECK(in_order(during, {"line 5\nline 6\n[", "/4] ", "\n[ 0:0", " ] target Console: loud job\n"}));
    for (int i = 0; i < 12; ++i)
        CHECK(has(seen.screen.text(), "line " + std::to_string(i) + "\n"));
    CHECK(has(seen.screen.text(), "Build completed successfully"));
}

TEST(build_gives_the_terminal_back_when_it_is_interrupted)
{
    Project project;
    project.add_slow_module("55");
    bool sent = false;
    const OnTerminal seen(project, {"-j2"}, [&](pid_t child, const Screen &) {
        if (!sent && project.sleeps()) {
            ::kill(child, SIGINT);
            sent = true;
        }
    });
    SAME(seen.code, 130);
    CHECK(has(seen.screen.text(), "#### build interrupted (00:"));
    CHECK(seen.screen.cursor);
    SAME(seen.screen.bottom, 23);
    CHECK(soon([&] { return project.running().empty(); }, 5));
}

namespace {

// A Ninja that only writes STREAM into the pipe
Said with_stream(const std::string &stream, int code)
{
    Project project;
    put(project.folder.path / "stream", stream);
    project.with["OPENWAVE_NINJA"] = put(project.folder.path / "fake-ninja", R"(#!/bin/bash
case $1 in
--help) echo "--frontend_file FILE" ;;
--version) echo fake ;;
*) cat "${0%/*}/stream" > "${@: -1}"; exit )" + std::to_string(code) + " ;;\nesac\n", 0755);
    return project.build();
}

const std::string hello = ninja_says::with_length(ninja_says::begun());

} // namespace

TEST(build_reports_a_message_that_ends_too_early)
{
    const Said said = with_stream(hello + ninja_says::number(500) + "short", 7);
    SAME(said.code, 7);
    CHECK(has(said.errors, "ninja frontend stream: stream ended inside a frame"));
}

TEST(build_skips_a_message_that_cannot_be_read)
{
    const Said said = with_stream(ninja_says::with_length("\x07\xff\xff") + hello + ninja_says::with_length(ninja_says::ended()), 0);
    SAME(said.code, 0);
    SAME(said.errors, "malformed frontend message skipped: it has an unknown kind of field\n");
}

TEST(build_reports_a_ninja_that_stops_too_early)
{
    const Said early = with_stream(hello, 0);
    CHECK(has(early.errors, "warning: the frontend stream ended before Ninja reported the end of the build"));
    const Said running = with_stream(hello + ninja_says::with_length(ninja_says::total(2) + ninja_says::started(1, "a job")), 3);
    SAME(running.code, 3);
    CHECK(has(running.output, "FAILED: a job\ntrue\nninja exited with actions still running\n"));
    // and one that never opens the pipe
    SAME(with_stream("", 0).code, 0);
}
