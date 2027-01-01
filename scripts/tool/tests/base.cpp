// The tools' own text, file and JSON helpers
#include "check.h"

#include "../digest.h"
#include "../json.h"

TEST(text_is_taken_apart_and_put_together)
{
    SAME(split("a::b", ':'), (Words{"a", "", "b"}));
    SAME(fields("  a \t b\n"), (Words{"a", "b"}));
    SAME(join({"a", "b"}, ", "), "a, b");
    SAME(replace("aXbX", "X", "--"), "a--b--");
    SAME(replace("same", "", "x"), "same"); // would never end otherwise
    SAME(cut("name=a=b", "=").second, "a=b");
    CHECK(is_number("12") && !is_number("") && !is_number("1a"));
}

TEST(json_keeps_its_order)
{
    const std::string text = "{\n  \"b\": [\n    1,\n    \"\\u00e4\"\n  ],\n  \"a\": null\n}";
    SAME(Json::parse(text).dump(), text);
    CHECK(Json::parse("{\"a\": 1, \"b\": 2}") == Json::parse("{\"b\": 2, \"a\": 1}"));
    for (const char *wrong : {"", "{", "[1,]", "{\"a\" 1}", "1 2", "\"\\x\""})
        FAILS(Json::parse(wrong), "");
}

TEST(sums_are_sha256)
{
    SAME(sha256(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    SAME(sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    SAME(sha256(std::string(1000000, 'a')), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(a_tree_is_copied_with_its_links)
{
    const TemporaryFolder folder;
    put(folder.path / "from/a/file", "text", 0750);
    put_link(folder.path / "from/link", "a/file");
    run({.words = {"touch", "-h", "-d", "2020-01-01", folder.path / "from/link"}});
    copy_tree(folder.path / "from", folder.path / "to", true);
    SAME(read(folder.path / "to/a/file"), "text");
    SAME(octal(mode_of(folder.path / "to/a/file")), "750");
    SAME(link_target(folder.path / "to/link"), "a/file");
    SAME(information(folder.path / "to/link").st_mtime, information(folder.path / "from/link").st_mtime);
}

TEST(wrong_options_are_refused)
{
    SAME(tool({"no-such-command"}).code, 2);
    SAME(tool({"split-rootfs", "--unknown"}).code, 2);
    SAME(tool({"label-ext4", "--help"}).code, 0);
}
