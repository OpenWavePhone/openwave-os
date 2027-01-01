// Tests for stage.cpp: trees that are put together from others
#include "../digest.h"
#include "../json.h"
#include "check.h"

namespace {

struct Stage {
    TemporaryFolder folder;
    const Path out = folder.path / "out", depfile = folder.path / "d", stamp = folder.path / "stamp";

    Said start(const std::string &command, const Words &more) const
    {
        Words words = {command, "--depfile=" + depfile.string(), "--stamp=" + stamp.string()};
        words.insert(words.end(), more.begin(), more.end());
        return tool(words);
    }
    Said merge(const Words &more) const
    {
        Words words = {"--output=" + out.string()};
        words.insert(words.end(), more.begin(), more.end());
        return start("merge-trees", words);
    }
};

} // namespace

TEST(stage_trees_may_only_share_files_that_are_the_same)
{
    const Stage all;
    const std::string one = all.folder.path / "one", two = all.folder.path / "two", three = all.folder.path / "three";
    const Path x = put(Path(one) / "usr/x", "x");
    put(Path(one) / "etc/y", "y");
    put(Path(two) / "usr/x", "x");
    put(Path(two) / "usr/z", "z");
    put(Path(three) / "usr/x", "different");
    WORKS(all.merge({"--entry=" + one, "--entry=" + two}));
    SAME(read(all.out / "usr/z") + read(all.out / "etc/y"), "zy");
    CHECK(has(read(all.depfile), x.string()));
    REFUSES(all.merge({"--entry=" + one, "--entry=" + three}), "usr/x differs");

    WORKS(all.merge({"--entry=" + one}));
    const std::string before = read(all.stamp);
    write(x, "changed");
    WORKS(all.merge({"--entry=" + one}));
    CHECK(read(all.stamp) != before);
}

TEST(stage_a_part_of_a_tree)
{
    const Stage all;
    const Path sdk = all.folder.path / "sdk", sysroot = sdk / "sysroot/t";
    for (const char *name : {"usr/lib64/liba.so.0", "usr/include/h.h", "usr/lib64/glib-2.0/x"})
        put(sysroot / name);
    put(sdk / "bin/tool");
    put_link(sysroot / "usr/lib64/liba.so", "liba.so.0");
    WORKS(all.merge({"--entry=" + sdk.string() + ":sysroot/t", "--exclude=usr/include", "--exclude=usr/lib64/glib-2.0"}));
    SAME(link_target(all.out / "usr/lib64/liba.so"), "liba.so.0");
    CHECK(is_file(all.out / "usr/lib64/liba.so.0"));
    for (const char *name : {"usr/include", "usr/lib64/glib-2.0", "bin", "sysroot"})
        CHECK(!present(all.out / name));
}

TEST(stage_headers_of_the_libraries_are_in_one_folder)
{
    const Stage all;
    const Path source = all.folder.path / "sdk";
    put(source / "libopenwave-a/A.h", "a");
    put(source / "libopenwave-b/B.h", "b");
    const Words words = {"--source=" + source.string(), "--destination=" + all.out.string()};
    WORKS(all.start("sdk-headers", words));
    SAME(read(all.out / "OpenWave/A.h"), "a");
    remove_file(source / "libopenwave-a/A.h");
    WORKS(all.start("sdk-headers", words));
    CHECK(!present(all.out / "OpenWave/A.h"));
    put(source / "libopenwave-a/B.h");
    REFUSES(all.start("sdk-headers", words), "two SDK headers named B.h");
}

TEST(stage_single_files_programs_and_patterns)
{
    const Stage all;
    const std::string from = all.folder.path / "from";
    for (const char *name : {"phoc", "phoc.ini", "data/a.quirks", "data/b.txt"})
        put(Path(from) / name, name);
    Words words = {"--stage=" + all.out.string(), "--file=" + from + "/phoc.ini=share/phoc.ini", "--program=" + from + "/phoc=bin/phoc",
                   "--glob=" + from + "/data=share/data=*.quirks"};
    WORKS(all.start("install-files", words));
    Words found;
    for (const Path &file : everything_in(all.out))
        if (is_file(file))
            found.push_back(path_below(file, all.out) + " " + octal(mode_of(file)));
    SAME(sorted(found), (Words{"bin/phoc " + octal(0755), "share/data/a.quirks " + octal(0644), "share/phoc.ini " + octal(0644)}));
    SAME(read(all.out / "share/data/a.quirks"), "data/a.quirks");
    words.push_back("--file=" + from + "/phoc.ini=share/phoc.ini");
    REFUSES(all.start("install-files", words), "installed twice");
}

TEST(stage_schemas_of_several_folders_are_compiled_together)
{
    const Stage all;
    const Path top = all.folder.path;
    const Path compiler = put(top / "compiler", "#!/bin/sh\ncd \"$3\" && cat *.xml > \"${2#--targetdir=}/gschemas.compiled\"\n", 0755);
    put(top / "a/one.gschema.xml", "one");
    put(top / "b/two.gschema.xml", "two");
    const Words words = {"--stage=" + all.out.string(), "--compile-schemas=" + compiler.string() + "=share/schemas", "--schemas=" + (top / "a").string(),
                         "--schemas=" + (top / "b").string()};
    WORKS(all.start("install-files", words));
    SAME(read(all.out / "share/schemas/gschemas.compiled"), "onetwo");
    CHECK(has(read(all.depfile), "two.gschema.xml"));
    put(top / "b/one.gschema.xml", "again");
    REFUSES(all.start("install-files", words), "one.gschema.xml is in");
}

TEST(stage_how_mesa_was_built)
{
    const TemporaryFolder folder;
    const Path libraries = folder.path / "sysroot/usr/lib64", record = folder.path / "mesa.json";
    for (const char *name : {"libEGL.so.1", "libGLESv2.so.2", "libgbm.so.1"})
        put(libraries / name, name);
    put(folder.path / "build/meson-info/intro-buildoptions.json", R"([{"name": "platforms", "value": ["wayland"]},
        {"name": "gallium-drivers", "value": ["virgl"]}, {"name": "legacy-wayland", "value": ["bind-wayland-display"]}])");
    put(folder.path / "patches/a.patch", "p");
    const auto start = [&] {
        return tool({"mesa-record", "--sysroot=" + (folder.path / "sysroot").string(), "--build=" + (folder.path / "build").string(),
                     "--patches=" + (folder.path / "patches").string(), "--output=" + record.string(), "--depfile=" + (folder.path / "d").string()});
    };
    WORKS(start());
    const Json found = Json::parse(read(record));
    SAME(found.find("libraries")->word("usr/lib64/libEGL.so.1"), sha256("libEGL.so.1"));
    SAME(found.find("patches")->word("a.patch"), sha256("p"));
    CHECK(found.is("bind_wayland_display"));
    remove_file(libraries / "libgbm.so.1");
    REFUSES(start(), "libgbm.so.1 is not installed");
}
