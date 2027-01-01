// Tests for patched.cpp: downloaded and patched sources
#include "../digest.h"
#include "check.h"

#include <cstdlib>

namespace {

struct Sources {
    TemporaryFolder folder;
    const Path copy = folder.path / "patched";

    Path patch_file(const std::string &name, const std::string &file, const std::string &change) const
    {
        return put(folder.path / name, "--- a/" + file + "\n+++ b/" + file + "\n" + change);
    }

    Said patch(const Path &source, const std::vector<Path> &patches, const Words &more = {}, const std::map<std::string, std::string> &with = {}) const
    {
        Words words = {"patch-source", "--source=" + source.string(), "--destination=" + copy.string(), "--stamp=" + (folder.path / "stamp").string()};
        for (const Path &file : patches)
            words.push_back("--patch=" + file.string());
        words.insert(words.end(), more.begin(), more.end());
        return tool(words, with);
    }
};

} // namespace

TEST(sources_a_download_is_checked_and_unpacked_once)
{
    needs({"tar", "curl"});
    const TemporaryFolder folder;
    put(folder.path / "content/pkg-1.0/hello.txt", "hello\n");
    const Path archive = folder.path / "pkg-1.0.tar.gz", to = folder.path / "to", cache = folder.path / "cache";
    run({.words = {"tar", "-czf", archive, "-C", folder.path / "content", "pkg-1.0"}});
    const auto fetch = [&](const std::string &sum) {
        return tool({"fetch-source", "--url=file://" + archive.string(), "--sha256=" + sum, "--archive-dir=" + cache.string(),
                     "--destination=" + to.string(), "--stamp=" + (folder.path / "stamp").string()});
    };
    REFUSES(fetch(std::string(64, '0')), "pinned 000");
    CHECK(!present(to) && !present(cache / "pkg-1.0.tar.gz"));
    const std::string sum = sha256(read(archive));
    WORKS(fetch(sum));
    SAME(read(to / "hello.txt"), "hello\n");
    const auto before = written(to / ".openwave-fetched");
    WORKS(fetch(sum));
    CHECK(before == written(to / ".openwave-fetched"));
}

TEST(sources_patches_only_change_the_copy)
{
    needs({"patch"});
    const Sources all;
    const Path file = put(all.folder.path / "upstream/a.txt", "one\n"), patch = all.patch_file("change.patch", "a.txt", "@@ -1 +1 @@\n-one\n+two\n");
    WORKS(all.patch(file.parent_path(), {patch}));
    SAME(read(all.copy / "a.txt"), "two\n");
    SAME(read(file), "one\n");
    const auto before = written(all.copy / ".openwave-patched");
    WORKS(all.patch(file.parent_path(), {patch}));
    CHECK(before == written(all.copy / ".openwave-patched"));
    write(file, "different\n");
    CHECK(all.patch(file.parent_path(), {patch}).code != 0);
}

TEST(sources_patches_that_the_source_has_already_are_left_out)
{
    needs({"patch"});
    const Sources all;
    const Path file = put(all.folder.path / "dirty/a.txt", "one\nline\n");
    const std::vector<Path> patches = {all.patch_file("first.patch", "a.txt", "@@ -1,2 +1,2 @@\n-one\n+two\n line\n"),
                                       all.patch_file("second.patch", "a.txt", "@@ -1,2 +1,2 @@\n two\n-line\n+last\n")};
    for (const char *text : {"one\nline\n", "two\nlast\n", "two\nline\n"}) {
        write(file, text);
        WORKS(all.patch(file.parent_path(), patches));
        SAME(read(all.copy / "a.txt"), "two\nlast\n");
    }
}

TEST(sources_only_some_folders_are_copied)
{
    needs({"patch"});
    const Sources all;
    const Path source = all.folder.path / "tree";
    put(source / "keep/f.txt", "keep\n");
    put(source / "skip/f.txt", "skip\n");
    put(source / "top.txt", "top");
    WORKS(all.patch(source, {all.patch_file("change.patch", "keep/f.txt", "@@ -1 +1 @@\n-keep\n+kept\n")}, {"--include=keep"}));
    SAME(read(all.copy / "keep/f.txt"), "kept\n");
    CHECK(is_file(all.copy / "top.txt") && !present(all.copy / "skip"));
}

TEST(sources_autoreconf_runs_in_the_copy)
{
    needs({"patch"});
    const Sources all;
    const Path source = put(all.folder.path / "auto/sub/configure.ac", "one\n").parent_path().parent_path();
    const Path fake = put(all.folder.path / "tools/autoreconf", "#!/bin/sh\n[ \"$1\" = -fi ] && cp \"$2/configure.ac\" \"$2/configure\"\n", 0755);
    const std::map<std::string, std::string> with = {{"PATH", fake.parent_path().string() + ":" + std::getenv("PATH")}};
    WORKS(all.patch(source, {all.patch_file("auto.patch", "sub/configure.ac", "@@ -1 +1 @@\n-one\n+two\n")}, {"--autoreconf=sub"}, with));
    SAME(read(all.copy / "sub/configure"), "two\n");
    CHECK(!present(source / "sub/configure"));
    write(fake, "#!/bin/sh\necho broken; exit 1\n");
    REFUSES(all.patch(source, {all.patch_file("auto.patch", "sub/configure.ac", "@@ -1 +1 @@\n-one\n+three\n")}, {"--autoreconf=sub"}, with), "broken");
}
