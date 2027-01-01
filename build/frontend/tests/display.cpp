// Tests for display.cpp and logs.cpp
#include "../display.h"
#include "../logs.h"
#include "ninja_says.h"
#include "screen.h"
#include "tests/check.h"

namespace {

Action action(long id, const std::string &name, double age = 0, bool console = false)
{
    Action action;
    action.id = id;
    action.description = name;
    action.command = "the command";
    action.console = console;
    action.seen = Clock::now() - std::chrono::milliseconds(long(age * 1000));
    return action;
}

// A terminal display whose text goes to a screen, and is kept as it was written too
struct Terminal {
    explicit Terminal(int columns = 60, int rows = 20, Look look = {})
        : size{columns, rows}, screen(columns, rows), display([this](std::string_view text) { take(text); }, [this] { return std::optional(size); }, look)
    {
    }
    void take(std::string_view text)
    {
        raw += text;
        screen.feed(text);
    }
    void start(Action each, Counts counts) { display.started(each, counts); }
    void finish(const Action &each, Counts counts, int status = 0, const std::string &output = {}) { display.finished({each, status, output, 1}, counts); }
    std::string pinned() const { return screen.text(screen.rows - display.pinned); }
    std::string scrolling() const { return screen.text(0, screen.rows - display.pinned); }

    TerminalDisplay::Size size;
    std::string raw;
    Screen screen;
    TerminalDisplay display;
};

struct Plain {
    explicit Plain(Look look = {}) : display([this](std::string_view more) { text += more; }, look) {}
    void finish(const Action &each, Counts counts, int status = 0, const std::string &output = {}) { display.finished({each, status, output, 1}, counts); }

    std::string text;
    PlainDisplay display;
};

} // namespace

TEST(terminal_shows_the_progress_and_how_long_each_action_runs)
{
    Terminal terminal;
    terminal.start(action(1, "target C++: appd", 12), {10, 0, 1, 0});
    terminal.start(action(2, "target SharedLib: libhalf.so", 24), {10, 0, 2, 0});
    terminal.finish(action(3, "target C++: libappdeploy"), {10, 3, 2, 0});
    terminal.display.draw();
    SAME(terminal.display.pinned, 5);
    SAME(terminal.pinned(), "[ 30% 3/10] target C++: libappdeploy\n[ 0:12 ] target C++: appd\n[ 0:24 ] target SharedLib: libhalf.so\n\n\n");
}

TEST(terminal_keeps_the_progress_below_what_is_printed)
{
    Terminal terminal(60, 12);
    terminal.start(action(1, "target Qt: slow"), {10, 0, 1, 0});
    for (int i = 0; i < 40; ++i)
        terminal.finish(action(2, "target C++: appd"), {10, 4, 1, 0}, 0, "appd: entry " + std::to_string(i) + "\n");
    terminal.display.draw();
    SAME(terminal.pinned(), "[ 40% 4/10] target C++: appd\n[ 0:00 ] target Qt: slow\n\n");
    CHECK(has(terminal.scrolling(), "[ 40% 4/10] target C++: appd\nappd: entry 39\n"));
    CHECK(!has(terminal.scrolling(), "slow"));
    CHECK(terminal.screen.scrolled > 0);
    SAME(terminal.screen.bottom, 12 - 3 - 1);
}

TEST(terminal_has_no_empty_line_above_the_progress)
{
    Terminal terminal(60, 12);
    terminal.raw.clear();
    terminal.finish(action(2, "a"), {10, 4, 1, 0}, 0, "text\n");
    CHECK(ends(without_escapes(terminal.raw), "[ 40% 4/10] a\ntext"));
    terminal.raw.clear();
    terminal.display.print("second");
    SAME(terminal.raw, "\nsecond");
}

TEST(terminal_keeps_the_last_progress_line_at_the_end)
{
    Terminal terminal(60, 12);
    terminal.finish(action(2, "Install: appd"), {3, 3, 0, 0});
    terminal.raw.clear();
    terminal.display.close();
    CHECK(has(terminal.raw, "[100% 3/3] Install: appd\n"));
    CHECK(terminal.raw.find("[100%") > terminal.raw.find("\x1b[r"));
    SAME(terminal.screen.bottom, 11);
    CHECK(terminal.screen.cursor);
    const size_t size = terminal.raw.size();
    terminal.display.close();
    terminal.display.refresh();
    terminal.display.resized();
    SAME(terminal.raw.size(), size);
}

TEST(terminal_keeps_a_quarter_of_its_lines_for_the_progress)
{
    SAME(Terminal(80, 8).display.pinned, 2);
    SAME(Terminal(80, 20).display.pinned, 5);
    SAME(Terminal(80, 100).display.pinned, 10);
    SAME(Terminal(80, 2).display.pinned, 1);
}

TEST(terminal_shows_as_many_actions_as_fit)
{
    Terminal terminal(60, 12);
    for (int i = 0; i < 8; ++i)
        terminal.start(action(i, "action " + std::to_string(i)), {8, 0, i + 1, 0});
    terminal.display.draw();
    SAME(terminal.pinned(), "[  0% 0/8] action 7\n[ 0:00 ] action 0\n[ 0:00 ] action 1\n");
}

TEST(terminal_cuts_long_lines)
{
    Terminal terminal(30, 12);
    terminal.start(action(1, std::string(100, 'x')), {1, 0, 1, 0});
    terminal.display.draw();
    SAME(terminal.pinned(), "[  0% 0/1] " + std::string(19, 'x') + "\n[ 0:00 ] " + std::string(21, 'x') + "\n\n");
    // and not in the middle of a letter
    Terminal other(30, 12);
    std::string umlauts;
    for (int i = 0; i < 50; ++i)
        umlauts += "ü";
    other.raw.clear();
    other.start(action(1, umlauts), {1, 0, 1, 0});
    other.display.draw();
    SAME(std::count(other.raw.begin(), other.raw.end(), '\xbc'), 19 + 21);
    SAME(std::count(other.raw.begin(), other.raw.end(), '\xc3'), 19 + 21);
}

TEST(terminal_follows_a_new_size)
{
    Terminal terminal;
    terminal.size = {60, 40};
    terminal.raw.clear();
    terminal.display.resized();
    SAME(terminal.display.pinned, 10);
    CHECK(has(terminal.raw, "\x1b[1;30r"));
    terminal.size = {60, 16};
    terminal.raw.clear();
    terminal.display.resized();
    SAME(terminal.display.pinned, 4);
    CHECK(has(terminal.raw, "\x1b[1;12r"));
}

TEST(terminal_prints_a_failure_with_its_command_and_output)
{
    Terminal terminal;
    terminal.start(action(1, "target C: broken"), {2, 0, 1, 0});
    terminal.finish(action(1, "target C: broken"), {2, 1, 0, 1}, 1, "error: nope\n");
    CHECK(has(terminal.screen.text(), "FAILED: target C: broken\nthe command\nerror: nope\n"));
}

TEST(terminal_keeps_a_failure_in_sight)
{
    Terminal terminal;
    terminal.finish(action(1, "a"), {3, 1, 0, 1}, 1, "error: nope\n");
    terminal.finish(action(2, "b"), {3, 2, 0, 1}, 0, "much text\n");
    CHECK(!has(terminal.raw, "much text"));
    terminal.display.close();
    CHECK(has(terminal.raw, "1 action completed after the action that failed. See verbose.log.gz"));
}

TEST(terminal_prints_what_ninja_says)
{
    Terminal terminal;
    terminal.raw.clear();
    terminal.display.said(Level::warning, "something odd");
    SAME(terminal.raw, "ninja: warning: something odd");
    terminal.display.said(Level::debug, "detail");
    CHECK(!has(terminal.raw, "detail"));
}

TEST(terminal_marks_slow_actions_unless_it_has_no_colors)
{
    Terminal colors, none(60, 20, {.color = false});
    for (Terminal *terminal : {&colors, &none}) {
        terminal->start(action(1, "slow", 65), {1, 0, 1, 0});
        terminal->display.draw();
    }
    CHECK(has(colors.raw, "\x1b[31m\x1b[1m[ 1:05 ]\x1b[0m slow"));
    CHECK(!has(none.raw, "\x1b[31m") && !has(none.raw, "\x1b[1m"));
    CHECK(has(none.raw, "[ 1:05 ] slow"));
    none.display.print("\x1b[31mred\x1b[0m text");
    CHECK(ends(none.raw, "red text") && !has(none.raw, "\x1b[31m"));
}

TEST(terminal_counts_on_while_nothing_happens)
{
    Terminal terminal;
    terminal.start(action(1, "tick", 7.3), {1, 0, 1, 0});
    terminal.display.draw();
    const size_t before = terminal.raw.size();
    for (int i = 0; i < 30 && terminal.raw.size() == before; ++i) {
        ::usleep(50000);
        terminal.display.refresh();
    }
    CHECK(terminal.raw.size() > before);
}

TEST(terminal_draws_once_for_many_events)
{
    Terminal terminal;
    terminal.raw.clear();
    for (int i = 0; i < 1000; ++i)
        terminal.start(action(i, "a"), {1000, 0, i, 0});
    CHECK(terminal.raw.size() < 5000);
    terminal.display.refresh();
    CHECK(has(terminal.pinned(), "[  0% 0/1000] a"));
}

TEST(terminal_keeps_the_progress_while_an_action_writes_itself)
{
    Terminal terminal(60, 14);
    terminal.start(action(1, "target Qt: slow", 5), {6, 0, 1, 0});
    terminal.start(action(2, "target Kernel: Linux", 0, true), {6, 1, 2, 0});
    for (int i = 0; i < 30; ++i)
        terminal.display.print("  CC      mm/file" + std::to_string(i) + ".o");
    terminal.display.draw();
    SAME(terminal.pinned(), "[ 16% 1/6] target Kernel: Linux\n[ 0:05 ] target Qt: slow\n[ 0:00 ] target Kernel: Linux\n");
    CHECK(has(terminal.scrolling(), "mm/file29.o"));
    CHECK(!has(terminal.pinned(), "mm/file"));
    terminal.finish(action(2, "target Kernel: Linux", 0, true), {6, 2, 1, 1}, 1, "kernel: build failed\n");
    CHECK(has(terminal.scrolling(), "mm/file29.o\nFAILED: target Kernel: Linux\nthe command\nkernel: build failed\n"));
    terminal.display.close();
    SAME(terminal.screen.top, 0);
    SAME(terminal.screen.bottom, 13);
}

TEST(plain_display_has_a_line_for_every_action)
{
    Plain plain;
    plain.finish(action(1, "target C++: appd"), {12480, 2372, 0, 0});
    plain.display.said(Level::info, "no work to do.");
    plain.finish(action(2, "target C: bad"), {12480, 2373, 0, 1}, 1, "\x1b[1mboom\x1b[0m\n");
    SAME(plain.text, "[ 19% 2372/12480] target C++: appd\nninja: no work to do.\nFAILED: target C: bad\nthe command\nboom\n");
}

TEST(plain_display_names_an_action_that_writes_itself_first_and_once)
{
    Plain plain;
    Action kernel = action(1, "target Kernel: Linux", 0, true), other = action(2, "other", 0, true);
    plain.display.started(kernel, {4, 1, 1, 0});
    SAME(plain.text, "[ 25% 1/4] target Kernel: Linux\n");
    plain.finish(kernel, {4, 2, 0, 0});
    SAME(plain.text, "[ 25% 1/4] target Kernel: Linux\n");
    plain.display.started(other, {4, 2, 1, 0});
    plain.finish(other, {4, 3, 0, 1}, 1, "failed\n");
    CHECK(ends(plain.text, "[ 50% 2/4] other\nFAILED: other\nthe command\nfailed\n"));
}

TEST(plain_display_can_be_quiet_or_verbose)
{
    Plain quiet({.quiet = true}), verbose({.verbose = true});
    for (Plain *plain : {&quiet, &verbose}) {
        plain->finish(action(1, "fine"), {2, 1, 0, 0});
        plain->display.said(Level::info, "chatter");
        plain->display.said(Level::error, "bad");
    }
    SAME(quiet.text, "ninja: error: bad\n");
    SAME(verbose.text, "[ 50% 1/2] the command\nninja: chatter\nninja: error: bad\n");
}

TEST(plain_display_has_no_escape_sequences)
{
    SAME(without_escapes("\x1b[1;31mred\x1b[0m \x1b]8;;http://a\x1b\\link\x1b]8;;\a end\x1b"), "red link end\x1b");
}

TEST(logs_leave_secrets_out)
{
    const std::string text = redacted("curl --token=abc123 -H \"Authorization: Bearer xyz\" https://user:pw@host/p password=hunter2");
    for (const char *secret : {"abc123", "xyz", "pw@", "hunter2"})
        CHECK(!has(text, secret));
    CHECK(has(text, "https://user:<redacted>@host/p"));
    SAME(redacted("Bearer myPassword: next and more"), "Bearer <redacted> <redacted> and more");
    for (const char *harmless : {"https://host/a:b", "make -j8 tokens.c", "see http://localhost:80/x"})
        SAME(redacted(harmless), harmless);
}

TEST(logs_keep_what_happened)
{
    needs({"gzip"});
    TemporaryFolder folder;
    for (const char *round : {"first", "second"}) {
        Logs logs(folder.path);
        Progress progress({&logs});
        logs.line(std::string(round) + " line");
        for (const std::string &message : {ninja_says::total(2) + ninja_says::started(1, "good", "cc good.c"), ninja_says::finished(1, 0, "a note\n"),
                                           ninja_says::started(2, "bad", "cc --password=secret bad.c"), ninja_says::finished(2, 1, "no\n")}) {
            logs.message(message);
            progress.take(message);
        }
        logs.close(Json::object({{"exit_status", 1}}));
    }
    const auto unpacked = [&](const char *name) { return ask({.words = {"gzip", "-dc", folder.path / name}}).output; };
    CHECK(has(read(folder.path / "build.log"), "second line") && !has(read(folder.path / "build.log"), "first line"));
    CHECK(has(read(folder.path / "build.log.old"), "first line"));
    CHECK(has(read(folder.path / "error.log"), "WARNINGS from good\na note\nFAILED: bad\n"));
    const std::string verbose = unpacked("verbose.log.gz");
    CHECK(has(verbose, "cc good.c") && has(verbose, "a note") && !has(verbose, "secret"));
    SAME(Json::parse(unpacked("build.trace.gz")).find("traceEvents")->items.size(), 2);
    const Json metrics = Json::parse(read(folder.path / "build_metrics.json"));
    SAME(metrics.find("exit_status")->number(), 1);
    SAME(metrics.find("slowest_actions")->items.size(), 2);
    SAME(metrics.find("failed_actions")->items.size(), 1);
    Messages messages;
    int count = 0;
    messages.add(read(folder.path / "build_progress.pb"), [&](std::string_view) { ++count; });
    SAME(count, 4);
}
