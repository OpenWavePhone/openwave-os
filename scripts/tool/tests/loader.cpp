// The phone's own loader, started inside a small tree. Needs an SDK and a runtime tree for this computer's processor.
#include "check.h"

#include "../runtime.h"

namespace {

// toolchain/ and rootfs/ on an x86_64 computer, and what build/ made in out/openwave-aarch64 on an ARM64 one
struct Places {
    Places()
    {
        if (processor() == "x86_64")
            return;
        const Path build = root() / "out/openwave-aarch64";
        target = "aarch64-unknown-openwave";
        loader = "lib/ld-linux-aarch64.so.1";
        sysroot = build / "openwave-sysroot" / target;
        busybox = build / "rootfs/bin/busybox";
        if (is_file(build / "args.gn"))
            for (const std::string &line : lines(read(build / "args.gn")))
                if (starts(line, "openwave_sdk = "))
                    sdk = strip(cut(line, "=").second, " \"");
    }
    std::string target = default_target, loader = "lib64/ld-linux-x86-64.so.2";
    Path sdk = root() / "toolchain", sysroot = sdk / "sysroot" / target, busybox = root() / "rootfs/bin/busybox";
};

struct Example {
    Example()
    {
        for (const Path &part : {at.sdk / "bin/clang", at.sysroot / "usr/lib/libz.so.1.3.1", at.busybox})
            if (!is_file(part))
                throw Skipped{"needs " + part.string()};
        for (const char *name : {"bin", "lib", "lib64", "usr/lib", "usr/lib64", "usr/bin"})
            make_folders(tree / name);
        compile("#include <zlib.h>\nint main(void) { return zlibVersion()[0] == 0; }\n", tree / "usr/bin/probe", {"-lz"});
        for (const std::string &name : {at.loader, std::string("lib64/libc.so.6"), std::string("lib64/libm.so.6")})
            copy_over(at.sysroot / name, tree / name);
        copy_over(at.busybox, tree / "bin/busybox");
        copy_over(at.sysroot / "usr/lib/libz.so.1.3.1", tree / "usr/lib/libz.so.1.3.1");
        // This leads to a file in the tree, not to one on this computer.
        put_link(tree / "usr/lib/libz.so.1", "/usr/lib/libz.so.1.3.1");
    }
    void compile(const std::string &text, const Path &output, const Words &more) const
    {
        Words words = {at.sdk / "bin/clang", "--target=" + at.target, "--sysroot=" + at.sysroot.string(), put(folder.path / "example.c", text),
                       "-L" + folder.path.string(), "-o", output};
        words.insert(words.end(), more.begin(), more.end());
        run({.words = words});
    }
    std::string load() const { return loader_list(tree, "/usr/bin/probe", at.target); }
    Words aliases() const { return library_aliases(tree, at.target); }
    const Places at;
    const TemporaryFolder folder;
    const Path tree = folder.path / "root";
};

} // namespace

TEST(the_loader_finds_libraries_through_their_new_links)
{
    const Example example;
    ::setenv("LD_LIBRARY_PATH", (example.tree / "usr/lib").c_str(), 1); // must not hide the missing link
    FAILS(example.load(), "libz.so.1");
    ::unsetenv("LD_LIBRARY_PATH");
    CHECK(one_of("usr/lib64/libz.so.1", example.aliases()));
    SAME(link_target(example.tree / "usr/lib64/libz.so.1"), "../lib/libz.so.1.3.1");
    CHECK(has(example.load(), "libz.so.1 => /usr/lib64/libz.so.1"));
    SAME(example.aliases(), Words{});
}

TEST(a_library_with_an_older_version_is_noticed)
{
    const Example example;
    const Path now = example.folder.path / "libversioned.so.1", old = example.tree / "usr/lib64/libversioned.so.1";
    for (const auto &[version, output] : {std::pair{"OPENWAVE_2", now}, std::pair{"OPENWAVE_1", old}})
        example.compile("int versioned_answer(void) { return 0; }\n", output,
                        {"-shared", "-fPIC", "-Wl,-soname,libversioned.so.1", "-Wl,--version-script="
                             + put(example.folder.path / version, std::string(version) + " { global: versioned_answer; local: *; };\n").string()});
    example.compile("extern int versioned_answer(void);\nint main(void) { return versioned_answer(); }\n", example.tree / "usr/bin/probe", {"-l:libversioned.so.1"});
    FAILS(example.load(), "OPENWAVE_2");
    copy_over(now, old);
    CHECK(has(example.load(), "libversioned.so.1"));
}

TEST(a_missing_function_is_noticed_without_starting_the_program)
{
    const Example example;
    const Path now = example.folder.path / "liblazy.so.1", old = example.tree / "usr/lib64/liblazy.so.1";
    const Words library = {"-shared", "-fPIC", "-Wl,-soname,liblazy.so.1"};
    example.compile("int lazy_answer(void) { return 42; }\n", now, library);
    example.compile("int different_answer(void) { return 0; }\n", old, library);
    example.compile("#include <fcntl.h>\n#include <unistd.h>\nextern int lazy_answer(void);\n"
                    "__attribute__((constructor)) static void init(void) { close(open(\"/early\", O_WRONLY|O_CREAT, 0600)); }\n"
                    "int main(void) { close(open(\"/started\", O_WRONLY|O_CREAT, 0600)); return lazy_answer(); }\n",
                    example.tree / "usr/bin/probe", {"-Wl,-z,lazy", "-l:liblazy.so.1"});
    FAILS(example.load(), "undefined symbol: lazy_answer");
    copy_over(now, old);
    CHECK(has(example.load(), "liblazy.so.1"));
    CHECK(!present(example.tree / "early") && !present(example.tree / "started"));
}

TEST(another_library_with_the_same_name_is_not_replaced)
{
    const Example example;
    const Path other = put(example.tree / "usr/lib64/libz.so.1", "something else");
    FAILS(example.aliases(), "Conflicting loader default");
    SAME(read(other), "something else");
    CHECK(!present(example.tree / "usr/lib64/libz.so.1.3.1"));
}

TEST(library_folders_stay_inside_the_tree)
{
    const TemporaryFolder folder;
    make_folders(folder.path / "outside");
    put_link(folder.path / "root/usr/lib64", folder.path / "outside");
    FAILS(library_aliases(folder.path / "root", default_target), "Unsafe runtime library directory");
    SAME(names_in(folder.path / "outside"), Words{});
}
