// Tests for toolchain.cpp and prebuilt.cpp, with compilers that only pretend
#include "../digest.h"
#include "../json.h"
#include "check.h"

#include <cstdlib>

namespace {

const std::string phone = "x86_64-unknown-openwave";
const Words kernel_tools = {"clang", "clang++", "ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy", "llvm-objdump", "llvm-readelf", "llvm-strip"};

// An SDK whose clang knows TRIPLE and one BACKEND
Path make_sdk(const Path &folder, const std::string &triple, const Words &without = {}, const std::string &backend = "x86-64")
{
    for (const char *name : {"clang", "clang++", "ld.lld", "llvm-ar", "llvm-nm", "llvm-ranlib", "llvm-strip", "llvm-objcopy", "llvm-readelf", "llvm-objdump"})
        if (!one_of(name, without))
            put(folder / "bin" / name, "#!/bin/sh\n", 0755);
    if (!one_of("clang", without))
        put(folder / "bin/clang", "#!/bin/sh\ncase \"$*\" in\n*--version*) echo 'clang version 99.0 (fake)';;\n*-print-effective-triple*) echo " + triple
            + ";;\n*--print-targets*) printf '  Registered Targets:\\n    " + backend + " - backend\\n';;\n*-print-resource-dir*) echo "
            + (folder / "lib/clang/99").string() + ";;\nesac\n", 0755);
    return folder;
}

Said verify(const Path &folder, const Path &sdk, const std::string &triple = phone)
{
    return tool({"verify-compiler", "--sdk=" + sdk.string(), "--triple=" + triple, "--sysroot=" + (sdk / "sysroot" / triple).string(),
                 "--stamp=" + (folder / "stamp").string(), "--depfile=" + (folder / "stamp.d").string()});
}

} // namespace

TEST(compiler_is_checked_and_written_down)
{
    const TemporaryFolder folder;
    const Path sdk = make_sdk(folder.path / "sdk", phone), stamp = folder.path / "stamp";
    WORKS(verify(folder.path, sdk));
    CHECK(has(read(stamp), "clang version 99.0") && has(read(stamp), "runtimes libclang_rt.builtins.a=missing"));
    CHECK(has(read(folder.path / "stamp.d"), "clang"));
    const auto before = written(stamp);
    WORKS(verify(folder.path, sdk));
    CHECK(before == written(stamp));
}

TEST(compiler_has_to_know_openwave)
{
    const TemporaryFolder folder;
    REFUSES(verify(folder.path, make_sdk(folder.path / "one", "x86_64-unknown-linux-gnu")), "does not know the target " + phone);
    REFUSES(verify(folder.path, make_sdk(folder.path / "two", "aarch64-unknown-openwave"), "aarch64-unknown-openwave"), "aarch64 backend");
    REFUSES(verify(folder.path, make_sdk(folder.path / "three", phone, {"ld.lld", "llvm-nm"})), "ld.lld, llvm-nm");
}

TEST(compiler_sysroot_has_to_be_complete)
{
    const TemporaryFolder folder;
    const Path sysroot = folder.path / "sysroot", sdk = folder.path / "sdk";
    for (const char *name : {"clang", "clang++"})
        put(sdk / "bin" / name, "#!/bin/sh\nout=\nwhile [ $# -gt 0 ]; do if [ \"$1\" = -o ]; then out=$2; fi; shift; done\n: > \"$out\"\n", 0755);
    put(sdk / "bin/llvm-readelf", "#!/bin/sh\necho '[Requesting program interpreter: /lib64/ld-linux-x86-64.so.2]'\n", 0755);
    for (const char *name : {"usr/include/stdio.h", "usr/include/features.h", "usr/include/linux/errno.h", "usr/include/c++/v1/__config_site",
                             "lib64/libc.so.6", "lib64/libm.so.6", "usr/lib64/crt1.o", "usr/lib64/crti.o", "usr/lib64/crtn.o", "usr/lib/libc++.so",
                             "usr/lib/libc++abi.so", "usr/lib/libunwind.so", "usr/include/gnu/stubs.h"})
        put(sysroot / name, "x");
    const auto check = [&] {
        return tool({"verify-sysroot", "--sdk=" + sdk.string(), "--sysroot=" + sysroot.string(), "--triple=" + phone, "--work=" + (folder.path / "work").string(),
                     "--stamp=" + (folder.path / "stamp").string(), "--depfile=" + (folder.path / "d").string()});
    };
    WORKS(check());
    CHECK(has(read(folder.path / "stamp"), "c++ smoke test links"));
    put(sysroot / "usr/include/gnu/stubs.h", "/* OpenWave bootstrap placeholder */\n");
    REFUSES(check(), "placeholder");
    remove_file(sysroot / "usr/lib/libc++.so");
    remove_file(sysroot / "lib64/libc.so.6");
    const Said said = check();
    REFUSES(said, "libc++.so");
    REFUSES(said, "libc.so.6");
}

TEST(compiler_sysroot_has_what_a_build_promised)
{
    const TemporaryFolder folder;
    put(folder.path / "usr/lib/libz.so");
    const Words words = {"check-provides", "--sysroot=" + folder.path.string(), "--stamp=" + (folder.path / "stamp").string(), "--provides=usr/lib/libz.so"};
    WORKS(tool(words));
    CHECK(is_file(folder.path / "stamp"));
    Words more = words;
    more.push_back("--provides=usr/lib/libgone.so");
    REFUSES(tool(more), "usr/lib/libgone.so");
}

namespace {

// A manifest with one compiler for the kernel, and the folders that it is downloaded to and unpacked in
struct Pinned {
    TemporaryFolder folder;
    const Path base = folder.path / "prebuilt", cache = folder.path / "cache", manifest = folder.path / "manifest.json";
    const std::string host = processor();
    const Path place = base / "kernel-llvm/21.1.8" / ("linux-" + host);

    // Packs the folder content/ with names below ARCHIVE
    Path pack(const Words &more = {}) const
    {
        const Path archive = folder.path / "llvm.tar.gz";
        Words words = {"tar", "-czf", archive, "-C", folder.path / "content"};
        words.insert(words.end(), more.begin(), more.end());
        for (const std::string &name : sorted(names_in(folder.path / "content")))
            words.push_back(name);
        run({.words = words, .quiet = true});
        return archive;
    }

    void pin(const Path &archive, std::string sum = {}, const std::string &arch = processor(), const Words &tools = {"clang"}) const
    {
        if (sum.empty())
            sum = sha256(read(archive));
        write(manifest, "{\"schema\": 1, \"toolchains\": {\"kernel-llvm\": {\"version\": \"21.1.8\", \"install_dir\": "
                        "\"out/prebuilt/kernel-llvm/{version}/{host}\", \"required_binaries\": [\"" + join(tools, "\", \"") + "\"], \"optional_binaries\": [], "
                        "\"artifacts\": [{\"host_os\": \"linux\", \"host_arch\": \"" + arch + "\", \"targets\": [\"x86_64\", \"aarch64\"], \"url\": \"file://"
                        + archive.string() + "\", \"sha256\": \"" + sum + "\", \"format\": \"tar.gz\"}]}}}");
    }

    Said start(const std::string &command, const Words &more = {}, const std::map<std::string, std::string> &with = {}) const
    {
        Words words = {command, "--manifest=" + manifest.string(), "--prebuilt-root=" + base.string(), "--host-os=linux"};
        if (!has(join(more, " "), "--id="))
            words.push_back("--id=kernel-llvm");
        if (!has(join(more, " "), "--host-arch="))
            words.push_back("--host-arch=" + host);
        words.insert(words.end(), more.begin(), more.end());
        return tool(words, with);
    }

    Said install(Words more = {}, const std::map<std::string, std::string> &with = {}) const
    {
        more.push_back("--cache=" + cache.string());
        return start("install-prebuilt", more, with);
    }
};

} // namespace

TEST(prebuilt_every_archive_of_the_repository_is_pinned)
{
    const Json manifest = Json::parse(read(root() / "build/prebuilts/manifest.json"));
    Words names, hosts;
    for (const auto &[name, compiler] : manifest.find("toolchains")->members) {
        names.push_back(name);
        for (const Json &artifact : compiler.find("artifacts")->items) {
            const std::string sum = artifact.word("sha256");
            CHECK(sum.size() == 64 && sum.find_first_not_of("0123456789abcdef") == std::string::npos);
            CHECK(starts(artifact.word("url"), "https://"));
            if (name == "kernel-llvm")
                hosts.push_back(artifact.word("host_arch"));
        }
    }
    SAME(sorted(names), (Words{"kernel-llvm", "openwave-llvm"}));
    SAME(sorted(hosts), (Words{"aarch64", "x86_64"}));
}

TEST(prebuilt_is_unpacked_and_used_again)
{
    needs({"tar", "curl"});
    const Pinned all;
    put(all.folder.path / "content/top/bin/clang", "binary", 0755);
    put(all.folder.path / "content/top/lib/x", "lib");
    const Path archive = all.pack();
    all.pin(archive);
    REFUSES(all.install({"--offline"}), "not installed");
    REFUSES(all.install({}, {{"OPENWAVE_PREBUILT_OFFLINE", "1"}}), "not installed");
    CHECK(!present(all.cache));
    REFUSES(all.install({"--expect-dir=" + (all.folder.path / "elsewhere").string()}), "the build expects");
    REFUSES(all.install({"--version=22.1.8"}), "pinned to 21.1.8");
    CHECK(!present(all.place));

    WORKS(all.install());
    SAME(read(all.place / "bin/clang"), "binary");
    SAME(strip(read(all.place / ".archive-sha256")), sha256(read(archive)));
    SAME(Json::parse(read(all.place / ".prebuilt.json")).find("binaries")->word("clang"), sha256("binary"));
    SAME(names_in(all.place.parent_path()), (Words{all.place.filename()}));
    remove_file(archive);
    const Said again = all.install({"--offline"});
    WORKS(again);
    CHECK(has(again.output, "present"));
}

TEST(prebuilt_wrong_manifests)
{
    needs({"tar", "curl"});
    const Pinned all;
    put(all.folder.path / "content/top/bin/clang", "binary", 0755);
    const Path archive = all.pack();
    all.pin(archive, "abc");
    REFUSES(all.install(), "invalid sha256");
    all.pin(archive, std::string(64, '0'));
    REFUSES(all.install(), "pinned 000");
    CHECK(!present(all.place) && (!present(all.cache) || names_in(all.cache).empty()));
    all.pin(all.folder.path / "missing.tar.gz", std::string(64, '0'));
    REFUSES(all.install(), "missing.tar.gz");
    all.pin(archive, {}, "x86_64");
    const Said said = all.install({"--host-arch=aarch64"});
    REFUSES(said, "no pinned prebuilt for host linux-aarch64");
    REFUSES(said, "linux-x86_64");
    REFUSES(all.install({"--host-arch=x86_64", "--target=riscv64"}), "cannot target riscv64");
    REFUSES(all.install({"--id=nope"}), "unknown prebuilt toolchain nope");
}

TEST(prebuilt_its_folder_is_named_after_version_and_computer)
{
    const Pinned all;
    for (const std::string arch : {"x86_64", "aarch64"}) {
        all.pin("/nowhere.tar.gz", std::string(64, '0'), arch);
        const Said said = all.start("prebuilt-path", {"--host-arch=" + arch});
        WORKS(said);
        SAME(strip(said.output), (all.base / "kernel-llvm/21.1.8" / ("linux-" + arch)).string());
    }
}

TEST(prebuilt_dangerous_archives)
{
    needs({"tar", "curl"});
    const std::pair<const char *, const char *> renames[] = {{"s,^evil,../escape,", "unsafe archive member"}, {"s,^evil,/absolute,", "unsafe archive member"},
                                                             {"s,^evil,second,", "expected one top-level directory"}};
    for (const auto &[rename, problem] : renames) {
        const Pinned all;
        put(all.folder.path / "content/top/bin/clang", "x");
        put(all.folder.path / "content/evil/file", "evil");
        all.pin(all.pack({"-P", std::string("--transform=") + rename}));
        REFUSES(all.install(), problem);
        CHECK(!present(all.place) && !present(all.folder.path / "escape") && !present("/absolute"));
    }
    const Pinned all;
    put(all.folder.path / "content/top/bin/clang", "x");
    put_link(all.folder.path / "content/top/bin/link", "../../../../etc/passwd");
    all.pin(all.pack());
    REFUSES(all.install(), "link");
    CHECK(!present(all.place));
}

TEST(prebuilt_an_unknown_folder_is_never_replaced)
{
    needs({"tar", "curl"});
    const Pinned all;
    put(all.folder.path / "content/top/bin/clang", "binary");
    all.pin(all.pack());
    put(all.place / "keep", "mine");
    REFUSES(all.install(), "is not the pinned kernel-llvm");
    SAME(read(all.place / "keep"), "mine");
}

namespace {

const char *const pretender = R"(
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *or(const char *name, const char *otherwise) { return getenv(name) ? getenv(name) : otherwise; }
int main(int count, char **words)
{
    const char *slash = strrchr(words[0], '/'), *name = slash ? slash + 1 : words[0];
    for (int at = 1; at < count; at++) {
        if (!strcmp(words[at], "--version"))
            return printf(strcmp(name, "ld.lld") ? "fake clang version %s\n" : "FakeLLD %s\n", or("FAKE_VERSION", "21.1.8")) < 0;
        if (!strcmp(words[at], "-print-resource-dir"))
            return puts(or("FAKE_RESOURCES", "/placeholder")) < 0;
        if (!strcmp(words[at], "-print-effective-triple"))
            return puts(or("FAKE_TRIPLE", "x86_64-pc-linux-gnu")) < 0;
        if (!strcmp(words[at], "--print-targets"))
            return printf("  Registered Targets:\n%s    x86-64     - 64-bit X86: EM64T and AMD64\n",
                          getenv("FAKE_NO_AARCH64") ? "" : "    aarch64    - AArch64 (little endian)\n") < 0;
    }
    return 0;
}
)";

// The same with a compiler in it
struct Verified : Pinned {
    std::map<std::string, std::string> with = {{"FAKE_RESOURCES", (place / "lib/clang/21").string()}};

    explicit Verified(const Words &without = {})
    {
        needs({"tar", "curl", "cc"});
        const Path source = put(folder.path / "fake.c", pretender), program = folder.path / "fake", top = folder.path / "content/llvm-21.1.8";
        run({.words = {"cc", "-o", program, source}});
        for (const std::string &name : kernel_tools) {
            if (one_of(name, without))
                continue;
            make_folders(top / "bin");
            copy_over(program, top / "bin" / name);
        }
        make_folders(top / "lib/clang/21");
        pin(pack(), {}, processor(), kernel_tools);
        WORKS(install());
    }

    Said verify(const std::map<std::string, std::string> &more = {}, Words words = {}) const
    {
        std::map<std::string, std::string> all = more;
        all.insert(with.begin(), with.end());
        words.insert(words.end(), {"--stamp=" + (folder.path / "stamp").string(), "--depfile=" + (folder.path / "stamp.d").string()});
        return start("verify-kernel-compiler", words, all);
    }
};

} // namespace

TEST(prebuilt_kernel_compiler_is_checked)
{
    const Verified all;
    const Path stamp = all.folder.path / "stamp";
    WORKS(all.verify());
    CHECK(has(read(stamp), "kernel-llvm 21.1.8") && has(read(stamp), "fake clang version 21.1.8"));
    CHECK(has(read(all.folder.path / "stamp.d"), "clang"));
    const auto before = written(stamp);
    WORKS(all.verify());
    CHECK(before == written(stamp));

    REFUSES(all.verify({{"FAKE_VERSION", "20.1.0"}}), "expected version 21.1.8");
    REFUSES(all.verify({{"FAKE_NO_AARCH64", "1"}}), "without the aarch64 backend");
    REFUSES(all.verify({{"FAKE_RESOURCES", "/usr/lib/llvm-21/lib/clang/21"}}), "resource directory");
    REFUSES(all.verify({{"FAKE_TRIPLE", phone}}), "OpenWave triple");
    REFUSES(all.verify({}, {"--forbid=" + (all.base / "kernel-llvm").string()}), "overlaps the userspace toolchain path");
}

TEST(prebuilt_kernel_compiler_has_to_be_complete)
{
    // This computer's own clang is no replacement
    const Verified all({"clang", "ld.lld", "llvm-nm"});
    const Said said = all.verify();
    REFUSES(said, "required tools missing");
    REFUSES(said, "clang, ld.lld, llvm-nm");
    CHECK(!present(all.folder.path / "stamp"));
}

TEST(prebuilt_kernel_compiler_that_was_changed)
{
    const Verified all;
    const Path clang = all.place / "bin/clang", record = all.place / ".prebuilt.json";
    const std::string script = "#!/bin/sh\necho clang version 21.1.8\n", before = sha256(read(clang));
    put(clang, script, 0755);
    REFUSES(all.verify(), "does not match the digest recorded at installation");
    write(record, replace(read(record), before, sha256(script)));
    REFUSES(all.verify(), "is not a");
}

TEST(prebuilt_kernel_compiler_that_is_missing)
{
    const Pinned all;
    all.pin("/nowhere.tar.gz", std::string(64, '0'));
    REFUSES(all.start("verify-kernel-compiler", {"--stamp=" + (all.folder.path / "stamp").string(), "--depfile=" + (all.folder.path / "d").string()}), "is not installed");
}
