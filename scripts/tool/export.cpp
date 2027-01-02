// The shared SDK in toolchain/: the patched Clang, Qt for this computer and for the phone, and OpenWave's own libraries
#include "base.h"
#include "digest.h"
#include "parts.h"
#include "programs.h"

#include <regex>

namespace {

const Words qt_programs = {"qmake-host6", "qtpaths-host6", "moc", "rcc", "qsb", "qmlcachegen"};
const Words wrapped_programs = {"qmake", "qmake6", "qtpaths", "qtpaths6"};

} // namespace

// Puts a tree or file over another one. Links are replaced, never followed.
void overlay(const Path &from, const Path &to)
{
    if (is_link(from)) {
        make_folders(to.parent_path());
        remove_file(to);
        make_link(link_target(from), to);
        return;
    }
    if (is_link(to))
        remove_file(to);
    if (!is_folder(from)) {
        make_folders(to.parent_path());
        copy_over(from, to);
        return;
    }
    make_folders(to);
    for (const std::string &name : names_in(from))
        overlay(from / name, to / name);
    copy_details(from, to);
}

namespace {

bool same(const Path &one, const Path &other)
{
    if (is_link(one) || is_link(other))
        return is_link(one) && is_link(other) && link_target(one) == link_target(other);
    return is_file(one) && is_file(other) && fs::file_size(one) == fs::file_size(other) && sha256_of_file(one) == sha256_of_file(other);
}

void merge_into(const Path &from, const Path &to)
{
    if (is_folder(from) && !is_link(from)) {
        make_folders(to);
        for (const std::string &name : names_in(from))
            merge_into(from / name, to / name);
        fs::remove(from);
    } else if (!present(to)) {
        fs::rename(from, to);
    } else if (same(from, to)) {
        remove_file(from);
    } else {
        fail("Conflicting SDK files: " + from.string() + " and " + to.string());
    }
}

} // namespace

std::string qt_version(const Path &prefix)
{
    Path file = prefix / "lib/cmake/Qt6/Qt6ConfigVersionImpl.cmake";
    if (!is_file(file))
        file = prefix / "lib/cmake/Qt6/Qt6ConfigVersion.cmake";
    if (!is_file(file))
        fail("Missing Qt installation metadata: " + file.string());
    const std::string text = read(file), before = "set(PACKAGE_VERSION \"";
    const size_t start = text.find(before);
    if (start == text.npos)
        fail("Cannot determine Qt version: " + file.string());
    return cut(text.substr(start + before.size()), "\"").first;
}

// Without anything that env.sh sets for the phone's programs
Command for_this_computer(const Path &sdk, const Words &words)
{
    Words folders;
    for (const std::string &folder : split(variable("PATH"), ':'))
        if (!folder.empty() && real(folder) != real(sdk / "bin"))
            folders.push_back(folder);
    return {.words = words,
            .with = {{"PATH", join(folders, ":")}},
            .without = {"CC", "CXX", "CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "CMAKE_TOOLCHAIN_FILE", "CMAKE_PREFIX_PATH", "QT_HOST_PATH",
                        "PKG_CONFIG_SYSROOT_DIR", "PKG_CONFIG_LIBDIR", "PKG_CONFIG_PATH", "QMAKESPEC", "QMAKEPATH", "QTDIR", "LD_LIBRARY_PATH"}};
}

void export_compiler(const Path &sdk, const Path &build, const Path &from)
{
    if (!from.empty()) {
        if (!is_file(from / "bin/clang"))
            fail("Missing modified Clang installation: " + from.string());
        if (real(from) != real(sdk))
            for (const char *name : {"bin", "lib", "libexec", "include", "share"})
                if (is_folder(from / name))
                    overlay(from / name, sdk / name);
    } else if (!is_file(sdk / "bin/clang")) {
        if (!is_file(build / "bin/clang") || !is_file(build / "cmake_install.cmake"))
            fail("Missing existing LLVM build: " + build.string() + "; provide --compiler-source");
        show_and_run({.words = {"cmake", "--install", build, "--prefix", sdk}});
    }
    show_and_run({.words = {sdk / "bin/clang", "--version"}});
}

void export_runtimes(const Path &sdk, const Path &build, const std::string &target)
{
    const Path resources = strip(answer({.words = {sdk / "bin/clang", "-print-resource-dir"}}));
    // LLVM doesn't install OpenWave's own start files and builtins.
    const Path staged = build / "lib/clang" / resources.filename() / "lib";
    if (is_folder(staged))
        overlay(staged, resources / "lib");
    const std::string archive = "libclang_rt.builtins-" + cut(target, "-").first + ".a";
    const Path built = root() / "out/compiler-rt-builtins/lib/linux";
    if (!is_file(resources / "lib/linux" / archive) && is_file(built / archive)) {
        make_folders(resources / "lib/linux");
        for (const Path &file : files_like(built, "*.a"))
            copy_over(file, resources / "lib/linux" / file.filename());
    }
    for (const char *name : {"clang_rt.crtbegin.o", "clang_rt.crtend.o", "libclang_rt.builtins.a"})
        if (!is_file(resources / "lib" / target / name))
            fail("Missing " + target + " compiler runtime " + name + "; restore it in the LLVM resource directory");
}

void export_host_qt(const Path &sdk, const std::string &version, const Path &build, const Path &source, int jobs, const Path &from,
                    const Path &dependencies)
{
    if (!from.empty()) {
        if (qt_version(from) != version)
            fail("Host Qt must match target Qt " + version + ": " + from.string());
        if (real(from) != real(sdk))
            for (const char *name : {"bin", "lib", "libexec", "include", "share", "plugins", "qml", "mkspecs", "doc", "translations"})
                if (is_folder(from / name))
                    overlay(from / name, sdk / name);
    } else if (std::any_of(qt_programs.begin(), qt_programs.end(), [&](const std::string &name) { return !is_file(sdk / "bin" / name); })) {
        const Path about = source / "qtbase/.cmake.conf";
        if (!is_file(about) || !has(read(about), "QT_REPO_MODULE_VERSION \"" + version + "\""))
            fail("Matching host Qt " + version + " sources required; provide --host-source or --qt-source");
        Command configure = for_this_computer(
            sdk, {"cmake", "-S", source, "-B", build, "-G", "Ninja", "-C", root() / "cross/qt-host-sdk.cmake", "-DCMAKE_BUILD_TYPE=Release",
                  "-DCMAKE_INSTALL_PREFIX=" + sdk.string(), "-DCMAKE_C_COMPILER=/usr/bin/cc", "-DCMAKE_CXX_COMPILER=/usr/bin/c++",
                  "-DQT_BUILD_TESTS=OFF", "-DQT_BUILD_EXAMPLES=OFF", "-DQT_BUILD_DOCS=OFF", "-DBUILD_WITH_PCH=OFF",
                  "-DQT_BUILD_SUBMODULES=qtbase;qtshadertools;qtdeclarative;qtsvg;qtimageformats"});
        if (is_folder(dependencies)) {
            // Qt needs a shared PNG library, so an earlier choice of a static one is looked up again.
            configure.words.insert(configure.words.end(), {"-DCMAKE_PREFIX_PATH=" + dependencies.string(), "-U", "PNG_LIBRARY_*"});
            Words folders;
            for (const Path &library : files_like(dependencies, "lib*"))
                for (const Path &path : everything_in(library))
                    if (path.filename() == "pkgconfig")
                        folders.push_back(path);
            configure.with["PKG_CONFIG_PATH"] = join(folders, ":");
            std::erase(configure.without, "PKG_CONFIG_PATH");
        }
        show_and_run(configure);
        show_and_run(for_this_computer(sdk, {"cmake", "--build", build, "--parallel", std::to_string(jobs)}));
        show_and_run(for_this_computer(sdk, {"cmake", "--install", build, "--prefix", sdk}));
    }
    if (qt_version(sdk) != version)
        fail("Exported host Qt does not match target Qt " + version);
    // qmake becomes qmake-host and qmake6 becomes qmake-host6: the plain names are for the phone.
    const auto host_name = [](const std::string &name) { return ends(name, "6") ? name.substr(0, name.size() - 1) + "-host6" : name + "-host"; };
    for (const std::string &name : wrapped_programs) {
        const Path program = sdk / "bin" / name, renamed = sdk / "bin" / host_name(name);
        if (is_link(program) && !fs::exists(renamed))
            make_link(host_name(Path(link_target(program)).filename()), renamed);
        else if (is_file(program) && is_elf(program))
            fs::rename(program, renamed);
    }
    if (is_folder(sdk / "libexec") && !is_link(sdk / "libexec"))
        merge_into(sdk / "libexec", sdk / "bin");
    if (!fs::exists(sdk / "libexec"))
        make_link("bin", sdk / "libexec");
    for (const std::string &name : qt_programs)
        if (!is_file(sdk / "bin" / name))
            fail("Missing host Qt tool: " + name);
}

void export_host_programs(const Path &sdk, const std::string &version, const Path &source)
{
    const Path patchelf = sdk / "bin/patchelf", scanner = sdk / "bin/qtwaylandscanner";
    if (!is_file(patchelf)) {
        if (const auto installed = find_program("patchelf")) {
            copy_over(*installed, patchelf);
        } else {
            const std::vector<Path> packages = files_like(root() / "out/host-packages", "patchelf_*_amd64.deb");
            if (packages.empty())
                fail("patchelf is required for relocatable host utilities");
            const TemporaryFolder work("openwave-host-tools-");
            show_and_run({.words = {"dpkg-deb", "-x", packages.back(), work.path}});
            copy_over(work.path / "usr/bin/patchelf", patchelf);
            copy_tree(work.path / "usr/share/doc/patchelf", sdk / "share/doc/patchelf", false);
        }
    }
    if (!is_file(scanner)) {
        const Path built = root() / "out/qtwaylandscanner-host/qtwaylandscanner", code = source / "qtbase/src/tools/qtwaylandscanner";
        if (!is_file(built)) {
            if (!is_file(code / "qtwaylandscanner.cpp"))
                fail("Missing qtwaylandscanner and its matching source");
            make_folders(built.parent_path());
            show_and_run(for_this_computer(sdk, {"/usr/bin/c++", "-std=c++17", "-O2", "-fPIC", code / "qtwaylandscanner.cpp",
                                                 "-I" + (sdk / "include").string(), "-I" + (sdk / "include/QtCore").string(),
                                                 "-L" + (sdk / "lib").string(), "-lQt6Core", "-o", built}));
        }
        copy_over(built, scanner);
    }
    show_and_run({.words = {patchelf, "--set-rpath", "$ORIGIN/../lib", scanner}});
    // It isn't built together with the rest of Qt, so CMake gets the file that says where it is from here.
    const Path package = sdk / "lib/cmake/Qt6WaylandScannerTools";
    if (is_file(package / "Qt6WaylandScannerToolsConfig.cmake"))
        return;
    make_folders(package);
    for (const char *name : {"Qt6WaylandClientMacros.cmake", "Qt6WaylandCompositorMacros.cmake"})
        copy_over(source / "qtbase/src/tools/qtwaylandscanner" / name, package / name);
    write(package / "Qt6WaylandScannerToolsConfig.cmake", R"(
if(NOT TARGET Qt6::qtwaylandscanner)
    add_executable(Qt6::qtwaylandscanner IMPORTED)
    set_target_properties(Qt6::qtwaylandscanner PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_LIST_DIR}/../../../bin/qtwaylandscanner")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/Qt6WaylandClientMacros.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Qt6WaylandCompositorMacros.cmake")
)");
    show_and_run({.words = {"cmake", "-DOPENWAVE_QT_VERSION=" + version, "-DOPENWAVE_PACKAGE_DIR=" + package.string(), "-P",
                            root() / "cross/qt-scanner-version.cmake"}});
}

// qmake and the others for the phone, which call the ones of this computer with the phone's settings
void write_wrappers(const Path &sdk, const std::string &target)
{
    const Path programs = sdk / "bin", qt = sdk / "sysroot" / target / "usr/bin";
    write(programs / "qt.conf", "[Paths]\nPrefix=..\nLibraryExecutables=bin\n");
    write(programs / "target_qt.conf", replace(R"([DevicePaths]
Prefix=/usr
[Paths]
Prefix=../sysroot/@TRIPLE@/usr
Headers=include
Libraries=lib
LibraryExecutables=libexec
Binaries=bin
Plugins=plugins
QmlImports=qml
ArchData=.
Data=.
HostPrefix=..
HostBinaries=bin
HostLibraries=lib
HostLibraryExecutables=bin
HostData=sysroot/@TRIPLE@/usr
Sysroot=../sysroot/@TRIPLE@
SysrootifyPrefix=false
TargetSpec=linux-clang
HostSpec=linux-g++
)", "@TRIPLE@", target));
    const std::string here = "#!/bin/sh\nscript_dir_path=$(CDPATH= cd -- \"$(dirname -- \"$(readlink -f -- \"$0\")\")\" && pwd)\n";
    const std::string qmake = here + replace(R"(export PATH="$script_dir_path:$PATH"
case " $* " in
    *" -query "*|*" -v "*|*" -version "*)
        exec "$script_dir_path/qmake-host6" -qtconf "$script_dir_path/target_qt.conf" "$@" ;;
esac
exec "$script_dir_path/qmake-host6" -qtconf "$script_dir_path/target_qt.conf" "$@" \
    "QMAKE_CC=$script_dir_path/clang" "QMAKE_CXX=$script_dir_path/clang++" \
    "QMAKE_LINK=$script_dir_path/clang++" "QMAKE_LINK_SHLIB=$script_dir_path/clang++" \
    "QMAKE_AR=$script_dir_path/llvm-ar cqs" \
    "QMAKE_CFLAGS+=--target=@TRIPLE@" "QMAKE_CXXFLAGS+=--target=@TRIPLE@" "QMAKE_LFLAGS+=--target=@TRIPLE@"
)", "@TRIPLE@", target);
    const std::string paths = here + "exec \"$script_dir_path/qtpaths-host6\" -qtconf \"$script_dir_path/target_qt.conf\" \"$@\"\n";
    const std::string cmake = here + "exec cmake -DCMAKE_TOOLCHAIN_FILE=\"$script_dir_path/../cmake/openwave-" + cut(target, "-").first
        + ".cmake\" \"$@\"\n";
    for (const auto &[name, text] : {std::pair<std::string, std::string>{"qmake", qmake}, {"qmake6", qmake}, {"qtpaths", paths}, {"qtpaths6", paths}, {"qt-cmake", cmake}}) {
        write(programs / name, text);
        set_mode(programs / name, 0755);
        remove_file(qt / name);
        make_link(path_below(programs / name, qt), qt / name);
    }
    remove_file(qt / "target_qt.conf");
    make_link(path_below(programs / "target_qt.conf", qt), qt / "target_qt.conf");
}

namespace {

// Paths of the folders that the files came from, as seen from each CMake file
void relocate(const Path &folder, const std::vector<std::pair<std::string, Path>> &places)
{
    for (const Path &file : everything_in(folder)) {
        if (file.extension() != ".cmake" || is_link(file))
            continue;
        const std::string before = read(file);
        std::string text = before;
        for (const auto &[old, now] : places)
            text = replace(text, old, "${CMAKE_CURRENT_LIST_DIR}/" + path_below(now, file.parent_path()));
        if (text != before)
            write(file, text);
    }
}

// The settings for CMake and Meson, and where Qt finds them
void write_settings(const Path &sdk, const std::string &target)
{
    const Path file = sdk / "cmake" / ("openwave-" + cut(target, "-").first + ".cmake");
    run({.words = {"bash", root() / "cross/cross-files.sh", "--sdk", sdk, "--target", target}});
    overlay(root() / "cross/cross-files.sh", sdk / "cmake/cross-files.sh");
    const Path qt = sdk / "sysroot" / target / "usr/lib/cmake/Qt6/qt.toolchain.cmake";
    const std::string start = "set(__qt_initially_configured_toolchain_file \"";
    std::string text = read(qt);
    for (size_t at = text.find(start); at != text.npos; at = text.find(start, at + 1)) {
        const size_t value = at + start.size(), end = text.find("\")", value);
        if (end != text.npos)
            text.replace(value, end - value, "${CMAKE_CURRENT_LIST_DIR}/" + path_below(file, qt.parent_path()));
    }
    write(qt, text);
}

void install_libraries(const Path &sdk, const std::string &target, int jobs)
{
    const char *const script = R"(set -euo pipefail
source "$1/env.sh" --build
openwave_cmake_configure -S "$1/userspace/sdk" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$OPENWAVE_CMAKE_TOOLCHAIN" -DCMAKE_INSTALL_PREFIX="$4"
cmake --build "$2" --parallel "$3"
cmake --install "$2"
)";
    run({.words = {"bash", "-c", script, "bash", root(), root() / "out" / ("sdk-" + target), std::to_string(jobs), sdk},
         .with = {{"OPENWAVE_SDK", sdk}, {"OPENWAVE_TARGET_TRIPLE", target}, {"OPENWAVE_BUILD_JOBS", std::to_string(jobs)}}});
}

} // namespace

int export_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool export-sdk [OPTIONS]\n"
                           "Puts the patched Clang, Qt and OpenWave's libraries into toolchain/, each from what is already built.\n"
                           "  --target TRIPLE             the phone's processor; default: x86_64-unknown-openwave\n"
                           "  --source FOLDER             the phone's libraries; default: out/legacy-fakeroot\n"
                           "  --compiler-source FOLDER    an installed patched Clang; default: what --compiler-build has\n"
                           "  --compiler-build FOLDER     default: out/llvm-build\n"
                           "  --host-source FOLDER        an installed Qt for this computer; default: the one in toolchain/\n"
                           "  --qt-source FOLDER          Qt's source, to build that one if it is missing; default: third_party/qt6\n"
                           "  --host-build FOLDER         where to build it; default: out/sdk-host-qt\n"
                           "  --host-dependencies FOLDER  what it needs, if it isn't installed here; default: out/sdk-host-dependencies/usr\n"
                           "  --jobs NUMBER               default: 4");
    const std::string target = options.value("--target", default_target), jobs_text = options.value("--jobs", "4");
    const Path source = real(options.value("--source", root() / "out/legacy-fakeroot")), compiler = options.value("--compiler-source");
    const Path compiler_build = options.value("--compiler-build", root() / "out/llvm-build"), host_source = options.value("--host-source");
    const Path qt_source = options.value("--qt-source", root() / "third_party/qt6"), host_build = options.value("--host-build", root() / "out/sdk-host-qt");
    const Path dependencies = options.value("--host-dependencies", root() / "out/sdk-host-dependencies/usr");
    options.rest(0, 0);
    const int jobs = is_number(jobs_text) ? std::stoi(jobs_text) : 0;
    if (jobs < 1)
        options.refuse("--jobs must be a number above 0");

    const Path sdk = root() / "toolchain", sysroot = sdk / "sysroot" / target;
    if (fs::exists(sdk / "clang") || fs::exists(sdk / "qt"))
        fail(sdk.string() + " has the layout of an earlier SDK, with clang and qt folders. Move it away first.");
    if (source == real(sysroot))
        fail("Source must be a separate target dependency installation");
    if (elf_machine(source / "usr/lib/libQt6Core.so.6") != machine_of(target))
        fail("Source Qt architecture does not match the SDK target");
    run({.words = {"bash", root() / "scripts/steps/llvm-patch.sh"}});
    make_folders(sdk);
    const Path host = real(host_source.empty() ? sdk : host_source);
    const std::string version = qt_version(source / "usr");
    if (!host_source.empty() && qt_version(host) != version)
        fail("Host Qt must match target Qt " + version + ": " + host.string());
    export_compiler(sdk, compiler_build, compiler);
    export_runtimes(sdk, compiler_build, target);
    export_host_qt(sdk, version, host_build, qt_source, jobs, host_source, dependencies);
    export_host_programs(sdk, version, qt_source);

    for (const char *name : {"lib", "lib64", "usr"})
        overlay(source / name, sysroot / name);
    // The phone's own programs don't belong into an SDK.
    remove_tree(sysroot / "usr/sbin");
    for (const char *name : {"audiod", "camerad", "connectivityd", "contactsd", "timed", "wallpaperagentd", "promptd", "openwave-portal"})
        remove_file(sysroot / "usr/libexec" / name);
    for (const char *pattern : {"ocean-*", "openwave-*"})
        for (const Path &file : files_like(sysroot / "usr/bin", pattern))
            remove_file(file);
    const Path qt = sysroot / "usr";
    relocate(sdk / "lib/cmake", {{root() / "qt-host", sdk}, {host, sdk}});
    relocate(qt / "lib/cmake", {{source / "usr", qt}, {root() / "fakeroot/usr", qt}, {root() / "qt-host", sdk}, {host, sdk}});
    for (const Path &file : everything_in(qt / "mkspecs"))
        if (file.extension() == ".pri")
            write(file, replace(replace(read(file), source.string(), "$$[QT_SYSROOT]"), (root() / "fakeroot").string(), "$$[QT_SYSROOT]"));
    write_wrappers(sdk, target);
    for (const std::string &name : names_in(sdk / "sysroot"))
        if (is_folder(sdk / "sysroot" / name / "usr/lib/cmake/Qt6"))
            write_settings(sdk, name);
    overlay(root() / "userspace/sdk/README.md", sdk / "README.md");
    install_libraries(sdk, target, jobs);
    say("Complete Clang, Qt and OpenWave API SDK exported: " + sdk.string());
    return 0;
}

// configure-cmake: a build folder that was made with another SDK starts over

namespace {

bool is_from_another_sdk(const Path &build, const Path &sdk, const std::string &target)
{
    if (!is_file(build / "CMakeCache.txt"))
        return false;
    const std::string cache = read(build / "CMakeCache.txt");
    const std::map<std::string, Path> expected = {
        {"CMAKE_C_COMPILER", sdk / "bin/clang"},
        {"CMAKE_CXX_COMPILER", sdk / "bin/clang++"},
        {"CMAKE_ASM_COMPILER", sdk / "bin/clang"},
        {"CMAKE_SYSROOT", sdk / "sysroot" / target},
        {"CMAKE_TOOLCHAIN_FILE", sdk / "cmake" / ("openwave-" + cut(target, "-").first + ".cmake")},
        {"QT_HOST_PATH", sdk}};
    for (const std::string &line : lines(cache)) {
        const auto [name, rest] = cut(line, ":");
        const std::string value = cut(rest, "=").second;
        if (const auto wanted = expected.find(name); wanted != expected.end() && !value.empty() && fs::absolute(value) != wanted->second)
            return true;
    }
    for (const char *language : {"C", "CXX", "ASM"}) {
        const std::string name = std::string("CMAKE_") + language + "_COMPILER";
        for (const Path &folder : files_like(build / "CMakeFiles", "*")) {
            const Path file = folder / (std::string("CMake") + language + "Compiler.cmake");
            if (!is_file(file))
                continue;
            const std::regex setting("set\\(" + name + "\\s+\"([^\"]+)\"\\)");
            std::smatch found;
            if (const std::string text = read(file); std::regex_search(text, found, setting) && fs::absolute(found[1].str()) != expected.at(name))
                return true;
        }
    }
    for (const char *folder : {"clang", "qt", "openwave-api"})
        if (has(cache, (sdk / folder).string() + "/"))
            return true;
    return false;
}

} // namespace

int configure_command(const Words &words)
{
    const auto separator = std::find(words.begin(), words.end(), "--");
    Options options(Words(words.begin(), separator), "Usage: openwave-tool configure-cmake --sdk FOLDER --target TRIPLE -- CMAKE-ARGUMENTS...");
    const Path sdk = fs::absolute(options.needed("--sdk"));
    const std::string target = options.needed("--target");
    options.rest(0, 0);
    Words arguments(separator == words.end() ? separator : separator + 1, words.end());
    for (const char *name : {"clang", "clang++"})
        if (!may_run(sdk / "bin" / name))
            fail("missing SDK compiler: " + (sdk / "bin" / name).string() + "; run scripts/openwave-tool export-sdk");
    Path build;
    for (size_t i = 0; i < arguments.size(); ++i) {
        if (arguments[i] == "-B" && i + 1 < arguments.size())
            build = fs::absolute(arguments[i + 1]);
        else if (starts(arguments[i], "-B") && arguments[i].size() > 2)
            build = fs::absolute(arguments[i].substr(2));
    }
    if (build.empty())
        options.refuse("an explicit CMake -B build directory is required");
    if (!one_of("--fresh", arguments) && is_from_another_sdk(build, sdk, target)) {
        say("Resetting stale CMake configuration in " + build.string() + " for SDK " + sdk.string());
        arguments.insert(arguments.begin(), "--fresh");
    }
    arguments.insert(arguments.begin(), "cmake");
    return status({.words = arguments});
}
