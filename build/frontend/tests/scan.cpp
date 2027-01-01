// Tests for scan.cpp
#include "../scan.h"
#include "tree.h"

#include <algorithm>

#include <fcntl.h>

namespace {

struct Scanned : Tree {
    using Tree::Tree;
    Found scan(bool again = false) const { return scan_source(source, out, again); }
    Json kept(const std::string &name) const { return Json::parse(read(out / "discovery" / name)); }
    std::string registry() const { return read(out / "discovery/module_registry.gni"); }
    // What is known about a repository
    Json repository(const std::string &name) const { return *kept("repository_inventory.json").find("repositories")->find(name); }
};

Words labels(const Found &found)
{
    Words all;
    for (const auto &[label, module] : found.modules)
        all.push_back(label);
    return all;
}

// One of the lines has both parts
bool says(const Words &all, const std::string &part, const std::string &other = {})
{
    return std::any_of(all.begin(), all.end(), [&](const std::string &line) { return has(line, part) && has(line, other); });
}

std::string module(const std::string &name)
{
    return "openwave_module(\"" + name + "\") {\n}\n";
}

const Words only_app = {"//app:app"};

} // namespace

TEST(scan_finds_the_declared_modules)
{
    Scanned tree;
    const Found found = tree.scan();
    SAME(labels(found), only_app);
    SAME(found.problems, Words{});
    SAME(tree.registry(), "openwave_discovered_modules = [\n  \"//app:app\",\n]\n");
}

TEST(scan_writes_nothing_when_nothing_has_changed)
{
    Scanned tree;
    CHECK(tree.scan().modules_changed);
    CHECK(!tree.scan().modules_changed); // now it knows the folder out/, which the first scan has made
    std::map<Path, long long> times;
    for (const Path &file : files_like(tree.out / "discovery", "*"))
        times[file] = written(file);
    SAME(times.size(), 5);
    CHECK(!tree.scan().modules_changed);
    for (const auto &[file, time] : times)
        CHECK(written(file) == time);
}

TEST(scan_gives_the_same_in_another_folder)
{
    Scanned tree;
    const Found found = tree.scan();
    const Path copy = tree.folder.path / "copy";
    copy_tree(tree.source, copy, true, "out");
    const Found other = scan_source(copy, copy / "out", false);
    SAME(other.modules_sum, found.modules_sum);
    SAME(other.build_files_sum, found.build_files_sum);
    SAME(read(copy / "out/discovery/source_files.json"), read(tree.out / "discovery/source_files.json"));
}

TEST(scan_reports_new_removed_and_moved_modules)
{
    Scanned tree;
    tree.scan();
    tree.put("system/services/example/BUILD.gn", module("example"));
    const Found added = tree.scan();
    SAME(added.messages, Words{"Discovered new module: system/services/example"});
    CHECK(added.modules_changed);
    CHECK(has(tree.registry(), "//system/services/example:example"));
    fs::rename(tree.source / "system/services", tree.source / "system/programs");
    SAME(tree.scan().messages, Words{"Module relocated: //system/services/example:example -> //system/programs/example:example"});
    remove_tree(tree.source / "system");
    SAME(tree.scan().messages, Words{"Module removed: //system/programs/example:example"});
    CHECK(!has(tree.registry(), "example"));
}

TEST(scan_refuses_two_modules_with_the_same_label)
{
    Scanned tree;
    tree.put("dup/BUILD.gn", module("x") + module("x"));
    SAME(tree.scan().problems, Words{"Duplicate module registration: //dup:x in dup/BUILD.gn"});
}

TEST(scan_leaves_out_comments_and_other_projects_and_the_output)
{
    Scanned tree;
    tree.put("notes/BUILD.gn", "# " + module("ghost") + "  # openwave_module(\"ghost2\") {\ngroup(\"g\") {\n}\n");
    tree.put("third_party/lib/BUILD.gn", module("vendored"));
    tree.put("out/junk/BUILD.gn", module("junk"));
    SAME(labels(tree.scan()), only_app);
}

TEST(scan_compares_new_and_removed_sources_with_the_build_file)
{
    Scanned tree;
    tree.scan();
    tree.put("app/extra.c", "int extra(void) { return 1; }\n");
    SAME(tree.scan().warnings, Words{"New file app/extra.c is not declared by app/BUILD.gn"});
    SAME(tree.scan().warnings, Words{});
    tree.change("app/BUILD.gn", "\"util.c\" ]", "\"util.c\", \"more.c\" ]");
    tree.put("app/more.c", "int more(void) { return 1; }\n");
    SAME(tree.scan().warnings, Words{});
    remove_file(tree.source / "app/util.c");
    SAME(tree.scan().problems, Words{"Source app/util.c was removed but app/BUILD.gn still lists it"});
}

TEST(scan_keeps_the_commit_and_sees_uncommitted_edits)
{
    Scanned tree;
    tree.scan();
    const Json before = tree.repository(".");
    SAME(before.word("kind"), "git");
    SAME(before.word("branch"), "main");
    SAME(before.word("head").size(), 40);
    tree.put("app/main.c", "int main(void) { return 1; }\n");
    tree.scan();
    const Json after = tree.repository(".");
    SAME(after.word("head"), before.word("head"));
    CHECK(after.word("dirty_digest") != before.word("dirty_digest"));
    tree.git({"checkout", "-q", "-b", "feature"});
    CHECK(says(tree.scan().log, "repository revision changed .", "feature"));
    SAME(tree.repository(".").word("branch"), "feature");
}

TEST(scan_sees_renamed_and_deleted_files_that_are_not_committed)
{
    Scanned tree;
    tree.put("app/with space.c", "");
    tree.git({"add", "-A"});
    tree.git({"commit", "-q", "-m", "second"});
    tree.scan();
    tree.git({"mv", "app/util.c", "app/helpers.c"});
    remove_file(tree.source / "app/main.c");
    remove_file(tree.source / "app/with space.c");
    const Found found = tree.scan();
    for (const char *line : {"source added app/helpers.c", "source removed app/util.c", "source removed app/main.c", "source removed app/with space.c"})
        CHECK(one_of(line, found.log));
    CHECK(!one_of("app/main.c", tree.kept("source_files.json").words(".")));
}

TEST(scan_looks_into_repositories_inside_the_source)
{
    Scanned tree;
    tree.put("vendor/inner/BUILD.gn", module("inner"));
    Tree::new_repository(tree.source / "vendor/inner");
    const Path other = tree.folder.path / "other";
    put(other / "BUILD.gn", module("part"));
    Tree::new_repository(other);
    tree.git({"submodule", "add", "-q", other, "libs/part"});
    SAME(labels(tree.scan()), (Words{"//app:app", "//libs/part:part", "//vendor/inner:inner"}));
    SAME(tree.repository("vendor/inner").word("kind"), "git");
    SAME(tree.repository("libs/part").word("kind"), "submodule");
}

TEST(scan_works_in_a_worktree)
{
    Scanned tree;
    const Path other = tree.folder.path / "worktree";
    tree.git({"worktree", "add", "-q", "-b", "side", other});
    SAME(labels(scan_source(other, other / "out", false)), only_app);
    const Json found = *Json::parse(read(other / "out/discovery/repository_inventory.json")).find("repositories")->find(".");
    SAME(found.word("kind"), "worktree");
    SAME(found.word("branch"), "side");
}

TEST(scan_takes_only_the_commit_of_big_projects)
{
    Scanned tree;
    tree.put("linux/BUILD.gn", module("kernelish"));
    Tree::new_repository(tree.source / "linux");
    SAME(labels(tree.scan()), only_app);
    CHECK(!tree.repository("linux").is("scanned"));
    SAME(tree.repository("linux").word("head").size(), 40);
}

TEST(scan_refuses_a_broken_repository)
{
    Scanned tree;
    tree.put("broken/.git", "not a pointer\n");
    SAME(tree.scan().problems, Words{"invalid .git metadata in broken"});
}

TEST(scan_keeps_an_eye_on_the_manifests_of_repo)
{
    Scanned tree;
    put(tree.folder.path / ".repo/manifest.xml", "<manifest/>\n");
    const Path file = put(tree.folder.path / ".repo/manifests/default.xml", "<manifest><project name=\"a\"/></manifest>\n");
    const std::string before = tree.scan().manifests_sum;
    const Json inventory = tree.kept("source_inventory.json");
    Words names;
    for (const auto &[name, sum] : inventory.find("manifests")->members)
        names.push_back(name);
    SAME(names, (Words{".repo/manifest.xml", ".repo/manifests/default.xml"}));
    CHECK(tree.kept("repository_inventory.json").is("repo_tool"));
    write(file, "<manifest><project name=\"b\"/></manifest>\n");
    CHECK(tree.scan().manifests_sum != before);
}

TEST(scan_works_without_git)
{
    Scanned tree(false);
    SAME(labels(tree.scan()), only_app);
    tree.put("later/BUILD.gn", module("later"));
    SAME(tree.scan().messages, Words{"Discovered new module: later"});
    tree.put("app/new.c", "int n;\n");
    CHECK(says(tree.scan().warnings, "app/new.c", "not declared"));
    remove_file(tree.source / "app/new.c");
    const Found found = tree.scan();
    SAME(found.problems, Words{});
    CHECK(one_of("source removed app/new.c", found.log));
}

TEST(scan_survives_broken_files_of_the_last_scan)
{
    Scanned tree;
    const Found found = tree.scan();
    for (const char *name : {"scan_cache.json", "source_inventory.json", "repository_inventory.json", "source_files.json"})
        put(tree.out / "discovery" / name, std::string("{ not json\0", 11));
    const Found after = tree.scan();
    SAME(after.warnings.size(), 4);
    SAME(after.problems, Words{});
    SAME(after.modules_sum, found.modules_sum);
    SAME(tree.scan().warnings, Words{});
    put(tree.out / "discovery/scan_cache.json", R"({"schema": 99, "dirs": {}, "hashes": {}})");
    const Found other = tree.scan();
    SAME(other.warnings, Words{"Discovery cache is invalid; rebuilding it."});
    SAME(labels(other), only_app);
}

TEST(scan_sees_a_change_that_keeps_the_size)
{
    Scanned tree;
    const std::string before = tree.scan().build_files_sum;
    tree.change("helper/BUILD.gn", "helper", "helpex");
    const std::string after = tree.scan().build_files_sum;
    CHECK(after != before);
    // Not even its time has changed. Only --rescan looks into the file then.
    const Path file = tree.source / "helper/BUILD.gn";
    const timespec times[] = {{0, UTIME_OMIT}, information(file).st_mtim};
    tree.change("helper/BUILD.gn", "helpex", "helpey");
    CHECK(!::utimensat(AT_FDCWD, file.c_str(), times, 0));
    SAME(tree.scan().build_files_sum, after);
    CHECK(tree.scan(true).build_files_sum != after);
}

namespace {

struct Generation : Scanned {
    void generate() const
    {
        ::put(build / "build.ninja", "x");
        Generated(out, source, build).save(scan());
    }
    Words reasons(bool anyway = false) const { return Generated(out, source, build).reasons(scan(), anyway); }
    const Path build = out / "b";
};

} // namespace

TEST(generation_starts_gn_only_if_it_must)
{
    Generation tree;
    SAME(tree.reasons(), Words{"build directory has not been generated"});
    tree.generate();
    SAME(tree.reasons(), Words{});
    SAME(tree.reasons(true), Words{"--force-gn requested"});
    tree.put("app/main.c", "int main(void) { return 2; }\n");
    tree.put("app/util.h", "int util(void);\nint other(void);\n");
    SAME(tree.reasons(), Words{});
}

TEST(generation_follows_build_files_arguments_and_modules)
{
    Generation tree;
    const std::string files = "BUILD.gn or .gni files changed";
    tree.generate();
    tree.put("helper/BUILD.gn", "group(\"helper\") {\n  deps = []\n}\n");
    SAME(tree.reasons(), Words{files});
    tree.generate();
    tree.put("gnlib/extra.gni", "x = 1\n");
    SAME(tree.reasons(), Words{files});
    tree.generate();
    tree.put("out/b/args.gn", "foo = 1\n");
    SAME(tree.reasons(), Words{"build arguments changed"});
    tree.generate();
    tree.put("new/BUILD.gn", module("new"));
    SAME(tree.reasons(), (Words{"module registry changed", files}));
}

TEST(generation_follows_branches_and_manifests)
{
    Generation tree;
    const Path manifest = put(tree.folder.path / ".repo/manifest.xml", "<manifest/>\n");
    tree.generate();
    SAME(tree.reasons(), Words{});
    write(manifest, "<manifest><remote/></manifest>\n");
    SAME(tree.reasons(), Words{"repository manifests changed"});
    tree.generate();
    tree.git({"checkout", "-q", "-b", "other"});
    SAME(tree.reasons(), Words{"repository . changed revision or branch"});
}

TEST(generation_starts_over_when_its_record_is_broken)
{
    Generation tree;
    tree.generate();
    for (const char *text : {"[[[", "{\"schema\": 2, \"builds\": {}}", "{\"schema\": 1, \"builds\": 3}"}) {
        put(tree.out / "discovery/discovery_state.json", text);
        CHECK(Generated(tree.out, tree.source, tree.build).broken);
        CHECK(one_of("discovery state was corrupted", tree.reasons()));
    }
    tree.generate();
    SAME(tree.reasons(), Words{});
}
