// Tests for progress.cpp
#include "../progress.h"
#include "ninja_says.h"
#include "tests/check.h"

namespace {

struct Listener : Watcher {
    Words events;
    void started(Action &action, const Counts &counts) override
    {
        events.push_back("started " + action.description + " " + std::to_string(action.slot) + " of " + std::to_string(counts.total));
    }
    void finished(const Result &result, const Counts &counts) override
    {
        events.push_back("finished " + result.action.description + " " + std::to_string(result.status) + " " + std::to_string(counts.finished) + "/"
                         + std::to_string(counts.total) + (result.output.empty() ? "" : " " + result.output));
    }
    void said(Level level, const std::string &text) override { events.push_back("said " + std::to_string(int(level)) + " " + text); }
};

Words cut_up(const std::string &stream, size_t size)
{
    Messages messages;
    Words found;
    for (size_t at = 0; at < stream.size(); at += size)
        messages.add(std::string_view(stream).substr(at, size), [&](std::string_view message) { found.emplace_back(message); });
    CHECK(messages.complete());
    return found;
}

} // namespace

TEST(ninja_messages_of_every_kind_are_read)
{
    Listener listener;
    Progress progress({&listener});
    CHECK(!progress.begun);
    progress.take(ninja_says::total(7) + ninja_says::begun() + ninja_says::started(3, "target C++: appd", "cc -c a.c")
                  + ninja_says::finished(3, 0, "warn") + ninja_says::message("hello", 1) + ninja_says::ended());
    SAME(listener.events, (Words{"started target C++: appd 0 of 7", "finished target C++: appd 0 1/7 warn", "said 1 hello"}));
    CHECK(progress.begun && progress.ended);
}

TEST(ninja_messages_may_have_a_negative_status_and_unknown_fields)
{
    Listener listener;
    Progress progress({&listener});
    progress.take(ninja_says::field(99, uint64_t(5)) + ninja_says::field(98, "text") + ninja_says::total(1) + ninja_says::started(1, "a"));
    progress.take(ninja_says::finished(1, -3));
    SAME(listener.events.back(), "finished a -3 1/1");
    SAME(progress.counts().failed, 1);
}

TEST(ninja_messages_that_are_broken_change_nothing)
{
    Listener listener;
    Progress progress({&listener});
    FAILS(progress.take(ninja_says::total(5) + ninja_says::number(4 << 3 | 2) + ninja_says::number(50) + "abc"), "longer than the message");
    FAILS(progress.take("\x07\xff\xff"), "unknown kind");
    FAILS(progress.take("\x08\xff"), "ends inside a number");
    SAME(progress.counts().total, 0);
    progress.take(ninja_says::total(9));
    SAME(progress.counts().total, 9);
}

TEST(ninja_messages_are_cut_out_of_the_stream_in_parts_of_any_size)
{
    const Words wanted = {ninja_says::total(1), "", ninja_says::started(1, std::string(300, 'x')), ninja_says::ended()};
    std::string stream;
    for (const std::string &each : wanted)
        stream += ninja_says::with_length(each);
    for (const size_t size : {1, 2, 3, 7, 100, 1000})
        CHECK(cut_up(stream, size) == wanted);
}

TEST(ninja_messages_with_a_wrong_or_huge_length_are_refused)
{
    const auto nothing = [](std::string_view) {};
    Messages open;
    open.add(ninja_says::number(500) + "short", nothing);
    CHECK(!open.complete());
    Messages wrong, huge;
    FAILS(wrong.add("\x80\x80\x80\x80\x80\x80", nothing), "length of a message is wrong");
    FAILS(huge.add(ninja_says::number((256 << 20) + 1), nothing), "too long");
}

TEST(progress_counts_and_gives_free_places_to_new_actions)
{
    Listener listener;
    Progress progress({&listener});
    progress.take(ninja_says::total(3) + ninja_says::started(0, "a") + ninja_says::started(1, "b") + ninja_says::finished(0));
    progress.take(ninja_says::started(2, "c"));
    SAME(listener.events.back(), "started c 0 of 3");
    SAME(progress.counts().running, 2);
    progress.take(ninja_says::finished(1) + ninja_says::finished(2, 1, "bad"));
    SAME(listener.events.back(), "finished c 1 3/3 bad");
    SAME(progress.counts().failed, 1);
    progress.take(ninja_says::finished(77)); // never started
    SAME(progress.counts().finished, 3);
}

TEST(progress_calls_what_still_ran_at_the_end_a_failure)
{
    Listener listener;
    Progress progress({&listener});
    progress.take(ninja_says::total(2) + ninja_says::started(0, "a") + ninja_says::started(1, "b"));
    progress.cancel("ninja is gone");
    SAME(progress.counts().failed, 2);
    SAME(progress.counts().running, 0);
    SAME(listener.events.back(), "finished b 1 2/2 ninja is gone");
}

TEST(progress_shows_percent_the_way_android_does)
{
    SAME((Counts{12480, 2372, 0, 0}.text()), "[ 19% 2372/12480] ");
    SAME((Counts{3, 3, 0, 0}.text()), "[100% 3/3] ");
    SAME((Counts{200, 1, 0, 0}.text()), "[  0% 1/200] ");
    SAME((Counts{0, 0, 0, 0}.text()), "[  0% 0/0] ");
}

TEST(progress_leaves_the_label_of_gn_out_of_descriptions)
{
    SAME(short_description("target Qt: Ocean Browser //build/x:y(//build/toolchain:z)", ""), "target Qt: Ocean Browser");
    SAME(short_description("target C++: appd", ""), "target C++: appd");
    SAME(short_description("Install: /System/Services/appd", ""), "Install: /System/Services/appd");
    SAME(short_description("COPY ~/a b", ""), "COPY ~/a b");
    SAME(short_description("", "cp a b\nsecond"), "cp a b");
    Listener listener;
    Progress progress({&listener});
    progress.take(ninja_says::started(1, "Regenerating ninja files", "gn gen", false, "build.ninja.stamp"));
    SAME(listener.events.back(), "started GN: Regenerating ninja files 0 of 0");
}
