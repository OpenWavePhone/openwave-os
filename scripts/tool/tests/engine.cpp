// The browser engine in an app's own folder, with small libraries in its place
#include "check.h"

#include "../engine.h"
#include "../programs.h"

namespace {

const std::string installed = "/Applications/com.example.engine", paths = installed + "/lib64:/usr/lib64:/usr/lib";
const std::vector<Part> parts = {{"usr/lib64/libengine.so.1", "lib64/libengine.so.1"},
                                 {"usr/libexec/helper", "sbin/helper"},
                                 {"usr/lib64/plugins/*.so", "plugins/p/"}};

// libengine needs liba, and the helper needs libengine and libc3
struct Example {
    Example()
    {
        needs({"cc", "patchelf"});
        put(source / "a.c", "int a(void){return 1;}\n");
        put(source / "b.c", "int a(void); int b(void){return a()+1;}\n");
        put(source / "c.c", "int c(void){return 3;}\n");
        put(source / "main.c", "int b(void); int c(void); int main(void){return b()+c()-5;}\n");
        make_folders(libraries / "plugins");
        make_folders(tree / "usr/libexec");
        const auto compile = [&](const std::string &name, const std::string &file, const Words &more) {
            Words words = {"cc", "-shared", "-fPIC", "-Wl,-soname," + name, "-o", libraries / name, source / file, "-L" + libraries.string()};
            words.insert(words.end(), more.begin(), more.end());
            run({.words = words});
        };
        compile("liba.so.1", "a.c", {});
        fs::rename(libraries / "liba.so.1", libraries / "liba.so.1.0");
        put_link(libraries / "liba.so.1", "liba.so.1.0");
        compile("libc3.so.1", "c.c", {});
        compile("libengine.so.1", "b.c", {"-l:liba.so.1"});
        run({.words = {"cc", "-o", tree / "usr/libexec/helper", source / "main.c", "-L" + libraries.string(), "-l:libengine.so.1", "-l:libc3.so.1",
                       "-Wl,--allow-shlib-undefined"}});
        copy_over(libraries / "libc3.so.1", libraries / "plugins/libplugin.so");
        for (const std::string &name : engine_folders)
            make_folders(bundle / name);
    }
    const TemporaryFolder folder;
    const Path source = folder.path / "src", tree = folder.path / "tree", libraries = tree / "usr/lib64", bundle = folder.path / "bundle";
};

Words needed(const Path &file)
{
    return read_elf(file).needed;
}

Words below_bundle(const Example &example, const std::vector<Path> &files)
{
    Words names;
    for (const Path &file : files)
        names.push_back(path_below(file, example.bundle));
    return sorted(names);
}

} // namespace

TEST(the_engine_is_copied_without_links)
{
    const Example example;
    const Words files = {"lib64/libengine.so.1", "plugins/p/libplugin.so", "sbin/helper"};
    SAME(below_bundle(example, add_engine(example.bundle, installed, {example.tree}, "patchelf", parts)), files);
    for (const std::string &file : files)
        SAME(read_elf(example.bundle / file).runpaths, (Words{paths}));
    for (const Path &path : everything_in(example.bundle))
        CHECK(!is_link(path));
    CHECK(may_run(example.bundle / "sbin/helper"));
}

TEST(a_missing_part_of_the_engine_is_noticed)
{
    const Example example;
    const Path empty = example.folder.path / "empty";
    add_engine(example.bundle, installed, {example.tree}, "patchelf", parts);
    CHECK(add_engine(example.bundle, installed, {empty}, "patchelf", parts).empty());
    FAILS(add_engine(example.folder.path / "other", installed, {empty}, "patchelf", parts), "");
}

TEST(the_engine_brings_only_libraries_that_the_system_lacks)
{
    const Example example;
    add_engine(example.bundle, installed, {example.tree}, "patchelf", parts);
    const Path base = example.folder.path / "base";
    put(base / "libc3.so.1", read(example.libraries / "libc3.so.1"));
    std::map<std::string, Path> libraries = {{"liba.so.1", example.libraries / "liba.so.1"}, {"libc3.so.1", example.libraries / "libc3.so.1"}};
    const Path libc = strip(answer({.words = {"cc", "-print-file-name=libc.so.6"}}));
    for (const char *file : {"lib64/libengine.so.1", "sbin/helper"})
        for (const std::string &name : needed(example.bundle / file))
            if (name != "libengine.so.1" && !libraries.count(name))
                libraries[name] = present(libc.parent_path() / name) ? libc.parent_path() / name : libc;
    const Words copied = below_bundle(
        example, add_engine_libraries(example.bundle, installed, libraries, {base, real(libc).parent_path(), "/usr/lib64", "/lib64", "/usr/lib", "/lib"}, needed));
    CHECK(one_of("lib64/liba.so.1", copied));
    CHECK(!one_of("lib64/libc3.so.1", copied));
    SAME(read_elf(example.bundle / "lib64/liba.so.1").runpaths, (Words{paths}));
    CHECK(!is_link(example.bundle / "lib64/liba.so.1"));
}

TEST(a_library_that_nobody_has_is_an_error)
{
    const Example example;
    add_engine(example.bundle, installed, {example.tree}, "patchelf", parts);
    FAILS(add_engine_libraries(example.bundle, installed, {}, {}, needed), "");
}
