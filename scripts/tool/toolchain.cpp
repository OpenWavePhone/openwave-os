// verify-compiler, verify-sysroot and check-provides: is what the build is about to use complete?
#include "base.h"

#include <algorithm>

#include <sys/stat.h>

namespace {

struct Processor {
    const char *backend, *loader;
};

Processor processor_of(const std::string &target)
{
    const std::string name = cut(target, "-").first;
    if (name == "x86_64")
        return {"x86-64", "/lib64/ld-linux-x86-64.so.2"};
    if (name == "aarch64")
        return {"aarch64", "/lib/ld-linux-aarch64.so.1"};
    fail("OpenWave has no target " + target);
}

std::string first_line(const std::string &text)
{
    return cut(text, "\n").first;
}

std::string size_and_time(const Path &path)
{
    struct stat about;
    if (::stat(path.c_str(), &about))
        fail("Cannot read " + path.string());
    return std::to_string(about.st_size) + ' ' + std::to_string(about.st_mtim.tv_sec);
}

// What the compiler prints, and an empty text if it fails
std::string compiler_says(const Path &clang, const Words &words)
{
    Words all = {clang};
    all.insert(all.end(), words.begin(), words.end());
    const Said said = ask({.words = all});
    return said.code ? std::string() : strip(said.output);
}

} // namespace

int verify_compiler_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool verify-compiler --sdk FOLDER --triple TRIPLE --sysroot FOLDER --stamp FILE --depfile FILE\n"
                           "           [--resource-dir FOLDER]\n"
                           "Checks that the SDK's compiler is complete and knows OpenWave's target.");
    const Path sdk = options.needed("--sdk"), sysroot = options.needed("--sysroot"), stamp = options.needed("--stamp");
    const std::string triple = options.needed("--triple"), depfile = options.needed("--depfile"), wanted = options.value("--resource-dir");
    options.rest(0, 0);
    Words missing;
    for (const char *name : {"clang", "clang++", "ld.lld", "llvm-ar", "llvm-nm", "llvm-ranlib", "llvm-strip", "llvm-objcopy", "llvm-readelf",
                             "llvm-objdump"})
        if (!is_file(sdk / "bin" / name))
            missing.push_back(name);
    if (!missing.empty())
        fail("compiler tools missing from " + (sdk / "bin").string() + ": " + join(missing, ", ")
             + ". Set openwave_llvm_mode to \"prebuilt\" or \"source\".");
    const Path clang = sdk / "bin/clang";
    const std::string version = first_line(compiler_says(clang, {"--version"}));
    if (version.empty())
        fail(clang.string() + " does not run");
    const std::string effective = compiler_says(clang, {"--target=" + triple, "-print-effective-triple"});
    if (effective != triple)
        fail(clang.string() + " does not know the target " + triple + " (reported " + (effective.empty() ? "nothing" : effective)
             + "); the OpenWave LLVM patch is missing");
    Words backends;
    for (const std::string &line : lines(compiler_says(clang, {"--print-targets"})))
        if (has(line, " - "))
            backends.push_back(fields(line)[0]);
    std::sort(backends.begin(), backends.end());
    if (const std::string backend = processor_of(triple).backend; !one_of(backend, backends))
        fail(clang.string() + " was built without the " + backend + " backend (registered: " + join(backends, ", ") + ")");
    const std::string resources = compiler_says(clang, {"-print-resource-dir"});
    if (!wanted.empty() && real(resources) != real(wanted))
        fail(clang.string() + " uses the resource directory " + resources + ", not " + wanted + "; set openwave_clang_version");
    std::string text = version + "\ntriple " + effective + "\nbackends " + join(backends, " ") + "\nruntimes";
    for (const char *name : {"libclang_rt.builtins.a", "clang_rt.crtbegin.o", "clang_rt.crtend.o"})
        text += std::string(" ") + name + '=' + (is_file(Path(resources) / "lib" / triple / name) ? "present" : "missing");
    text += std::string("\nsysroot ") + (is_folder(sysroot / "usr/include") ? "present " : "missing ") + sysroot.string() + '\n';
    Words used;
    for (const char *name : {"clang", "ld.lld", "llvm-ar"}) {
        used.push_back(sdk / "bin" / name);
        text += std::string(name) + ' ' + size_and_time(used.back()) + '\n';
    }
    const bool changed = write_if_changed(stamp, text);
    write_depfile(depfile, stamp, used);
    say(version + ": " + (changed ? "verified" : "unchanged"));
    return 0;
}

int verify_sysroot_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool verify-sysroot --sdk FOLDER --sysroot FOLDER --triple TRIPLE --work FOLDER --stamp FILE\n"
                           "           --depfile FILE\n"
                           "Checks that the sysroot is complete, and compiles and links a small C and a small C++ program with it.");
    const Path sdk = options.needed("--sdk"), sysroot = options.needed("--sysroot"), work = options.needed("--work");
    const std::string triple = options.needed("--triple"), stamp = options.needed("--stamp"), depfile = options.needed("--depfile");
    options.rest(0, 0);
    const Path first = sysroot / "usr/lib64", second = sysroot / "lib64", libraries = sysroot / "usr/lib";
    Words missing;
    for (const char *name : {"usr/include/stdio.h", "usr/include/features.h", "usr/include/linux/errno.h", "usr/include/c++/v1/__config_site"})
        if (!is_file(sysroot / name))
            missing.push_back(sysroot / name);
    for (const std::string name : {"libc.so.6", "crt1.o", "crti.o", "crtn.o", "libm.so.6"})
        if (!fs::exists(first / name) && !fs::exists(second / name))
            missing.push_back(name + " in " + first.string() + " or " + second.string());
    for (const char *name : {"libc++.so", "libc++abi.so", "libunwind.so"})
        if (!fs::exists(libraries / name))
            missing.push_back(libraries / name);
    if (!missing.empty())
        fail("sysroot is incomplete, missing:\n  " + join(missing, "\n  "));
    const Path stubs = sysroot / "usr/include/gnu/stubs.h";
    if (!is_file(stubs) || has(read(stubs), "placeholder"))
        fail(stubs.string() + " is missing or still a bootstrap placeholder");

    make_folders(work);
    const std::string loader = processor_of(triple).loader;
    std::string text;
    const auto try_language = [&](const std::string &language, const char *compiler, const char *file, const char *code) {
        const Path source = work / file, program = source.string() + ".out";
        write(source, code);
        remove_file(program);
        const Said said = ask({.words = {sdk / "bin" / compiler, "--target=" + triple, "--sysroot=" + sysroot.string(), source, "-o", program}});
        if (said.code)
            fail(language + " smoke test failed to compile and link:\n" + said.errors);
        if (!has(ask({.words = {sdk / "bin/llvm-readelf", "-l", program}}).output, loader))
            fail(language + " smoke binary does not request " + loader);
        text += language + " smoke test links; interpreter " + loader + '\n';
    };
    try_language("c", "clang", "smoke.c", "#include <stdio.h>\nint main(void) { puts(\"openwave\"); return 0; }\n");
    try_language("c++", "clang++", "smoke.cc",
                 "#include <iostream>\n#include <stdexcept>\n"
                 "int main() { try { throw std::runtime_error(\"x\"); } catch (const std::exception &) {}\n"
                 "std::cout << \"openwave\" << std::endl; return 0; }\n");

    Words used = {sysroot / "usr/include/stdio.h", stubs, libraries / "libc++.so", fs::exists(first / "libc.so.6") ? first / "libc.so.6" : second / "libc.so.6"};
    for (const std::string &file : used)
        text += path_below(file, sysroot) + ' ' + size_and_time(file) + '\n';
    const bool changed = write_if_changed(stamp, text);
    write_depfile(depfile, stamp, used);
    say("sysroot " + sysroot.string() + ": " + (changed ? "verified" : "unchanged"));
    return 0;
}

int provides_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool check-provides --sysroot FOLDER --stamp FILE [--provides FILE]...\n"
                           "Checks that a ready-made sysroot has these files.");
    const Path sysroot = options.needed("--sysroot"), stamp = options.needed("--stamp");
    Words wanted = options.values("--provides"), missing;
    options.rest(0, 0);
    for (const std::string &file : wanted)
        if (!fs::exists(sysroot / file))
            missing.push_back(file);
    if (!missing.empty())
        fail(sysroot.string() + " does not provide: " + join(missing, ", "));
    std::sort(wanted.begin(), wanted.end());
    write_if_changed(stamp, join(wanted, "\n") + '\n');
    say("sysroot provides " + std::to_string(wanted.size()) + " expected paths");
    return 0;
}
