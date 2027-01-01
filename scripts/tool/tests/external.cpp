// Tests for external.cpp, with small projects that only need make
#include "../external.h"
#include "../digest.h"
#include "check.h"

#include <cstdlib>

namespace {

struct Projects {
    TemporaryFolder folder;
    const Path sysroot = folder.path / "sysroot", manifests = folder.path / "manifests", stamps = folder.path / "stamps";

    Path project(const std::string &name, const std::string &makefile) const
    {
        return put(folder.path / "src" / name / "Makefile", makefile).parent_path();
    }

    // One that installs FILES (place below /usr, contents)
    Path project(const std::string &name, const std::map<std::string, std::string> &files) const
    {
        std::string makefile = "all:\n\t@true\n\ninstall:\n";
        const Path top = folder.path / "src" / name;
        for (const auto &[place, text] : files) {
            const std::string own = Path(place).filename();
            put(top / own, text);
            makefile += "\tinstall -D -m 0644 " + own + " $(DESTDIR)/usr/" + place + "\n";
        }
        return project(name, makefile);
    }

    Said build(const std::string &name, const Path &source, const Words &more = {}, const std::map<std::string, std::string> &with = {}) const
    {
        Words words = {"external-build", "--name=" + name, "--source=" + source.string(), "--work=" + (folder.path / "work" / name).string(),
                       "--install-root=" + sysroot.string(), "--stamp=" + (stamps / name).string() + ".stamp",
                       "--manifest=" + (manifests / name).string() + ".json", "--manifest-dir=" + manifests.string(),
                       "--depfile=" + (folder.path / name).string() + ".d", "--jobs=1"};
        if (more.empty() || !starts(more.front(), "--kind="))
            words.push_back("--kind=make");
        words.insert(words.end(), more.begin(), more.end());
        return tool(words, with);
    }

    std::string installed(const std::string &name) const { return read(sysroot / "usr" / name); }
    std::string depfile(const std::string &name) const { return read(folder.path / (name + ".d")); }
};

} // namespace

TEST(external_an_install_has_files_a_manifest_and_a_depfile)
{
    needs({"make"});
    const Projects all;
    const Path alpha = all.project("alpha", {{"lib/a.txt", "a"}});
    put_link(alpha / "dangling", "missing");
    put(alpha / "subprojects/.wraplock");
    put(alpha / "subprojects/real.wrap");
    put(alpha / "list#C");
    put(alpha / "with space");
    put(alpha / "cost$1");
    const size_t before = everything_in(alpha).size();
    WORKS(all.build("alpha", alpha));
    SAME(all.installed("lib/a.txt"), "a");
    SAME(everything_in(alpha).size(), before);
    const std::string manifest = read(all.manifests / "alpha.json");
    CHECK(has(manifest, "usr/lib/a.txt") && has(manifest, sha256("a")));

    const std::string depfile = all.depfile("alpha"), top = alpha.string();
    CHECK(starts(depfile, (all.stamps / "alpha.stamp").string() + ":"));
    for (const char *wanted : {"/Makefile", "/subprojects/real.wrap", "/list\\#C", "/with\\ space", "/cost$$1"})
        CHECK(has(depfile, top + wanted));
    CHECK(!has(depfile, "wraplock") && !has(depfile, "dangling"));
}

TEST(external_an_unchanged_project_writes_nothing)
{
    needs({"make"});
    const Projects all;
    const Path alpha = all.project("alpha", {{"lib/a.txt", "a"}});
    WORKS(all.build("alpha", alpha));
    const auto manifest = written(all.manifests / "alpha.json"), stamp = written(all.stamps / "alpha.stamp");
    const Said again = all.build("alpha", alpha);
    WORKS(again);
    CHECK(has(again.output, "unchanged"));
    CHECK(manifest == written(all.manifests / "alpha.json") && stamp == written(all.stamps / "alpha.stamp"));
}

TEST(external_a_file_belongs_to_one_project)
{
    needs({"make"});
    const Projects all;
    WORKS(all.build("alpha", all.project("alpha", {{"lib/shared.txt", "one"}, {"lib/same.txt", "same"}})));
    const Path beta = all.project("beta", {{"lib/shared.txt", "two"}});
    REFUSES(all.build("beta", beta), "usr/lib/shared.txt (owned by alpha)");
    SAME(all.installed("lib/shared.txt"), "one");
    WORKS(all.build("beta", beta, {"--allow-overwrite"}));
    SAME(all.installed("lib/shared.txt"), "two");
    WORKS(all.build("gamma", all.project("gamma", {{"lib/same.txt", "same"}})));
}

TEST(external_private_roots_are_apart)
{
    needs({"make"});
    const Projects all;
    WORKS(all.build("alpha", all.project("alpha", {{"lib/a.txt", "one"}}), {"--private-root"}));
    WORKS(all.build("beta", all.project("beta", {{"lib/a.txt", "two"}}), {"--private-root"}));
}

TEST(external_files_that_a_project_drops_disappear)
{
    needs({"make"});
    const Projects all;
    WORKS(all.build("alpha", all.project("alpha", {{"lib/a.txt", "a"}, {"lib/b.txt", "b"}})));
    CHECK(present(all.sysroot / "usr/lib/b.txt"));
    WORKS(all.build("alpha", all.project("alpha", {{"lib/a.txt", "a"}})));
    CHECK(present(all.sysroot / "usr/lib/a.txt") && !present(all.sysroot / "usr/lib/b.txt"));
}

TEST(external_seeds_single_files_links_and_removals)
{
    needs({"make"});
    const Projects all;
    const Path seeded = all.project("seeded", "all:\n\tcp .config built.txt\ninstall:\n\tinstall -D -m 0644 built.txt $(DESTDIR)/usr/share/built.txt\n");
    for (const std::string text : {"one", "two"}) {
        const Path seed = put(all.folder.path / "seed.config", text);
        WORKS(all.build("seeded", seeded, {"--seed=" + seed.string() + "=.config"}));
        SAME(all.installed("share/built.txt"), text);
    }

    const Path manual = all.project("manual", "all:\n\tprintf lib > libx.a\ninstall:\n\texit 1\n");
    const Path extra = put(all.folder.path / "extra.pc", "pc");
    WORKS(all.build("manual", manual, {"--skip-install", "--install-file=libx.a=usr/lib64/libx5.a", "--install-file=libx.a=usr/bin/unwanted",
                                       "--install-file=" + extra.string() + "=usr/lib64/pkgconfig/x.pc", "--remove=usr/bin/unwanted",
                                       "--symlink=usr/link=lib64/libx5.a", "--create-if-missing=usr/include/gnu/stubs.h=placeholder",
                                       "--create-if-missing=usr/lib64/libx5.a=ignored"}));
    SAME(all.installed("lib64/libx5.a"), "lib");
    SAME(all.installed("lib64/pkgconfig/x.pc"), "pc");
    SAME(strip(all.installed("include/gnu/stubs.h")), "placeholder");
    SAME(link_target(all.sysroot / "usr/link"), "lib64/libx5.a");
    CHECK(!present(all.sysroot / "usr/bin/unwanted"));
}

TEST(external_environment_of_a_project)
{
    needs({"make"});
    const Projects all;
    const Path project = all.project("environment", "all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)/usr\n"
                                                    "\tprintf '%s\\n' \"[$$CFLAGS]\" \"[$$KEPT]\" \"$$PATH\" > $(DESTDIR)/usr/found.txt\n");
    WORKS(all.build("environment", project, {"--env=KEPT=yes", "--env=PATH=/first:@PATH@"}, {{"CFLAGS", "-DLEAK"}, {"KEPT", "no"}}));
    const Words found = lines(all.installed("found.txt"));
    SAME(found[0], "[]");
    SAME(found[1], "[yes]");
    CHECK(starts(found[2], "/first:") && has(found[2], std::getenv("PATH")));
}

TEST(external_depfile_folders)
{
    needs({"make"});
    const Projects all;
    const Path alpha = all.project("alpha", {{"lib/a.txt", "a"}});
    const Path inside = put(alpha / "inside/one.txt"), outside = put(alpha / "outside.txt"), shared = put(all.folder.path / "extra/shared.cmake");
    WORKS(all.build("alpha", alpha, {"--depfile-root=" + shared.parent_path().string()}));
    for (const Path &file : {alpha / "Makefile", inside, outside, shared})
        CHECK(has(all.depfile("alpha"), file.string()));
    WORKS(all.build("alpha", alpha, {"--depfile-root=inside"}));
    CHECK(has(all.depfile("alpha"), inside.string()) && !has(all.depfile("alpha"), outside.string()));
}

TEST(external_a_relocatable_install_has_no_prefix)
{
    needs({"make"});
    const Projects all;
    const Path project = all.project("host", "all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)$(PREFIX)/bin\n"
                                             "\techo $(PREFIX) > $(DESTDIR)$(PREFIX)/bin/where\n");
    const std::string prefix = all.folder.path / "host-root";
    WORKS(all.build("host", project, {"--prefix=" + prefix, "--relocatable", "--install-arg=PREFIX=" + prefix}));
    SAME(strip(read(all.sysroot / "bin/where")), prefix);
}

TEST(external_a_build_in_the_source_folder_makes_no_copy)
{
    needs({"make"});
    const Projects all;
    const Path project = all.project("inplace", "inst:\n\tmkdir -p $(OUT)\n\techo $(NAME) > $(OUT)/value.txt\n");
    WORKS(all.build("inplace", project, {"--in-place", "--no-build", "--install-target=inst", "--no-destdir-variable",
                                         "--install-arg=OUT=@DESTDIR@/usr/share", "--install-arg=NAME=@SOURCE@"}));
    SAME(strip(all.installed("share/value.txt")), project.string());
    CHECK(!present(all.folder.path / "work/inplace/src"));
}

TEST(external_configure_only_installs_nothing)
{
    needs({"make"});
    const Projects all;
    const Said said = all.build("alpha", all.project("alpha", {{"lib/a.txt", "a"}}), {"--configure-only"});
    WORKS(said);
    CHECK(has(said.output, "configured"));
    CHECK(!present(all.sysroot) && !present(all.manifests / "alpha.json"));
}

TEST(external_a_project_has_to_install_what_it_promised)
{
    needs({"make"});
    const Projects all;
    const Path alpha = all.project("alpha", {{"lib/a.txt", "a"}});
    WORKS(all.build("alpha", alpha, {"--provides=usr/lib/a.txt"}));
    const Said said = all.build("alpha", alpha, {"--provides=usr/lib/a.txt", "--provides=usr/lib/missing.txt"});
    REFUSES(said, "usr/lib/missing.txt");
    CHECK(!has(said.errors, "usr/lib/a.txt"));
}

TEST(external_install_targets_run_one_after_the_other)
{
    needs({"make"});
    const Projects all;
    const Path project = all.project("multi", "all:\n\t@true\none:\n\tmkdir -p $(DESTDIR)/usr\n\techo 1 > $(DESTDIR)/usr/one.txt\n"
                                              "two:\n\tcat $(DESTDIR)/usr/one.txt > $(DESTDIR)/usr/two.txt\n");
    WORKS(all.build("multi", project, {"--install-target=one", "--install-target=two"}));
    SAME(strip(all.installed("two.txt")), "1");
}

TEST(external_a_configure_script_with_another_name)
{
    needs({"make"});
    const Projects all;
    const Path top = all.folder.path / "src/scripted";
    put(top / "Makefile.in", "all:\n\t@true\ninstall:\n\tmkdir -p $(DESTDIR)/usr\n\tcp args.txt $(DESTDIR)/usr/args.txt\n");
    put(top / "Configure", "#!/bin/sh\necho \"$@\" > args.txt\ncp \"$(dirname \"$0\")/Makefile.in\" Makefile\n", 0755);
    WORKS(all.build("scripted", top, {"--kind=autotools", "--configure-script=Configure", "--configure-arg=linux-x86_64"}));
    CHECK(has(all.installed("args.txt"), "linux-x86_64"));
    WORKS(all.build("copied", top, {"--kind=autotools", "--configure-script=Configure", "--configure-arg=copy", "--copy-source", "--allow-overwrite"}));
    SAME(sorted(names_in(top)), (Words{"Configure", "Makefile.in"}));
}

TEST(external_objects_of_other_builds_are_not_copied)
{
    const TemporaryFolder folder;
    put(folder.path / "tree/a.c", "int a;");
    put(folder.path / "tree/a.o", "\x7f" "ELF old");
    put(folder.path / "tree/notes.o", "not an object");
    sync_source(folder.path / "tree", folder.path / "copy", folder.path / "copy.json");
    SAME(sorted(names_in(folder.path / "copy")), (Words{"a.c", "notes.o"}));
}

TEST(external_cmake_looks_again_for_features_that_nobody_chose)
{
    const TemporaryFolder folder;
    const Path cache = put(folder.path / "CMakeCache.txt", "//Auto\nFEATURE_auto:BOOL=OFF\n\n//Given\nFEATURE_given:BOOL=ON\n\nQT_FEATURE_auto:INTERNAL=OFF\n"
                                                           "\n//Type\nCMAKE_BUILD_TYPE:STRING=Release\n");
    drop_computed_features(cache, {"-DFEATURE_given=ON", "-DOTHER=1"});
    const std::string text = read(cache);
    CHECK(has(text, "//Given\nFEATURE_given:BOOL=ON") && has(text, "CMAKE_BUILD_TYPE:STRING=Release"));
    CHECK(!has(text, "FEATURE_auto") && !has(text, "//Auto"));
}

TEST(external_a_project_that_is_configured_again_does_not_see_its_last_install)
{
    const TemporaryFolder folder;
    const Path own = put(folder.path / "usr/lib/own.txt"), foreign = put(folder.path / "usr/lib/foreign.txt");
    Installed usr;
    usr.kind = Installed::folder;
    retract({{"usr/lib/own.txt", {}}, {"usr/lib/foreign.txt", {}}, {"usr/lib", usr}}, folder.path, {{"usr/lib/foreign.txt", {}}});
    CHECK(!present(own) && present(foreign) && is_folder(folder.path / "usr/lib"));
}

TEST(external_folders_get_their_mode_unless_projects_disagree)
{
    const TemporaryFolder folder;
    const Path from = folder.path / "from", to = folder.path / "to";
    make_folders(from / "var/private");
    make_folders(from / "usr/shared");
    const auto with_mode = [](unsigned mode) {
        Installed entry;
        entry.kind = Installed::folder;
        entry.mode = mode;
        return entry;
    };
    const Files files = {{"var", with_mode(0755)}, {"var/private", with_mode(0700)}, {"usr", with_mode(0755)}, {"usr/shared", with_mode(0755)}};
    merge_files(from, to, files, {}, {});
    SAME(octal(mode_of(to / "var/private")), octal(0700));
    set_mode(to / "var/private", 0775);
    set_mode(to / "usr/shared", 0775);
    reconcile_folders(files, to, {{"usr/shared", {0750}}});
    SAME(octal(mode_of(to / "var/private")), octal(0700));
    SAME(octal(mode_of(to / "usr/shared")), octal(0775));
}
