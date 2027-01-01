// Filling the SDK in toolchain/, and packing one that works anywhere
#include "check.h"

#include "../parts.h"

namespace {

const std::string triple = default_target, program("\x7f" "ELF a program");

Path host_qt(const Path &folder, const std::string &version)
{
    put(folder / "lib/cmake/Qt6/Qt6ConfigVersion.cmake", "include(Qt6ConfigVersionImpl.cmake)");
    put(folder / "lib/cmake/Qt6/Qt6ConfigVersionImpl.cmake", "set(PACKAGE_VERSION \"" + version + "\")");
    for (const char *name : {"bin/qmake6", "bin/qtpaths6", "libexec/moc", "libexec/rcc", "libexec/qsb", "libexec/qmlcachegen"})
        put(folder / name, program, 0755);
    put_link(folder / "bin/qmake", "qmake6");
    put_link(folder / "bin/qtpaths", "qtpaths6");
    return folder;
}

} // namespace

TEST(a_second_export_updates_files_and_keeps_links)
{
    const TemporaryFolder folder;
    const Path from = folder.path / "from", sdk = folder.path / "sdk", library = put(from / "lib/library.so.1", "old");
    put_link(from / "lib/library.so", "library.so.1");
    put_link(from / "lib64", "lib");
    put_link(from / "missing-manual", "manual.1");
    overlay(from, sdk);
    put(sdk / "public-api", "stays");
    write(library, "new");
    overlay(from, sdk);
    SAME(read(sdk / "lib/library.so"), "new");
    SAME(link_target(sdk / "lib64"), "lib");
    SAME(link_target(sdk / "missing-manual"), "manual.1");
    SAME(read(sdk / "public-api"), "stays");
}

TEST(qt_for_this_computer_goes_to_bin_without_its_sysroot)
{
    const TemporaryFolder folder;
    const Path from = host_qt(folder.path / "from", "6.11.2"), sdk = folder.path / "sdk";
    put(from / "sysroot/library", "for the phone");
    make_folders(sdk);
    export_host_qt(sdk, "6.11.2", folder.path / "build", folder.path / "qt", 1, from);
    SAME(qt_version(sdk), "6.11.2");
    SAME(real(sdk / "bin/qmake-host"), real(sdk / "bin/qmake-host6"));
    SAME(real(sdk / "bin/qtpaths-host"), real(sdk / "bin/qtpaths-host6"));
    SAME(read(sdk / "bin/moc"), program);
    CHECK(is_link(sdk / "libexec"));
    CHECK(!present(sdk / "sysroot"));
}

TEST(another_qt_version_is_refused_before_anything_is_copied)
{
    const TemporaryFolder folder;
    const Path from = host_qt(folder.path / "from", "6.10.2"), sdk = folder.path / "sdk";
    make_folders(sdk);
    FAILS(export_host_qt(sdk, "6.11.2", folder.path / "build", folder.path / "qt", 1, from), "must match target Qt 6.11.2");
    SAME(names_in(sdk), Words{});
}

TEST(programs_for_this_computer_are_built_without_the_phones_settings)
{
    const std::map<std::string, std::string> phone = {{"CC", "clang-for-the-phone"}, {"CXXFLAGS", "--sysroot=/phone"},
                                                      {"CMAKE_TOOLCHAIN_FILE", "phone.cmake"}, {"PKG_CONFIG_SYSROOT_DIR", "/phone"}};
    std::map<std::string, std::optional<std::string>> before;
    for (const auto &[name, value] : phone) {
        before[name] = ::getenv(name.c_str()) ? std::optional<std::string>(::getenv(name.c_str())) : std::nullopt;
        ::setenv(name.c_str(), value.c_str(), 1);
    }
    const TemporaryFolder folder;
    make_folders(folder.path / "bin");
    Command command = for_this_computer(folder.path, {"/usr/bin/env"});
    command.with["PATH"] += ":" + (folder.path / "elsewhere").string();
    const std::string path = variable("PATH");
    ::setenv("PATH", ((folder.path / "bin").string() + ":/usr/bin").c_str(), 1);
    command = for_this_computer(folder.path, {"/usr/bin/env"});
    ::setenv("PATH", path.c_str(), 1);
    const Words settings = lines(answer(command));
    for (const auto &[name, value] : before)
        value ? ::setenv(name.c_str(), value->c_str(), 1) : ::unsetenv(name.c_str());
    CHECK(one_of("PATH=/usr/bin", settings));
    for (const auto &[name, value] : phone)
        for (const std::string &line : settings)
            CHECK(!starts(line, name + "="));
}

TEST(openwaves_start_files_reach_the_sdk)
{
    const TemporaryFolder folder;
    const Path sdk = folder.path / "sdk", resources = sdk / "lib/clang/23", build = folder.path / "llvm-build";
    const Words names = {"clang_rt.crtbegin.o", "clang_rt.crtend.o", "libclang_rt.builtins.a"};
    put(sdk / "bin/clang", "#!/bin/sh\necho " + resources.string() + "\n", 0755);
    for (const std::string &name : names)
        put(build / "lib/clang/23/lib" / triple / name, "built for the phone");
    export_runtimes(sdk, build, triple);
    for (const std::string &name : names)
        SAME(read(resources / "lib" / triple / name), "built for the phone");
}

TEST(a_packed_sdk_does_not_know_where_it_was_made)
{
    SAME(relocatable("lib/pkgconfig/a.pc", "prefix=/made/here\n", {"/made/here"}), "prefix=${pcfiledir}/../..\n");
    SAME(relocatable("lib/cmake/a.cmake", "set(A \"/made/here/lib\")\n", {"/made/here"}), "set(A \"${CMAKE_CURRENT_LIST_DIR}/../../lib\")\n");
    SAME(relocatable("mkspecs/a.pri", "A = /made/here/lib\n", {"/made/here"}), "A = $$PWD/../lib\n");
    SAME(relocatable("share/readme", "nothing to change", {"/made/here"}), "nothing to change");
    FAILS(relocatable("bin/unknown", "/made/here", {"/made/here"}), "no rule");
}

TEST(links_of_a_packed_sdk_stay_inside)
{
    const TemporaryFolder folder;
    const Path sdk = folder.path / "sdk";
    put(sdk / "lib/a.so.1");
    put(folder.path / "outside");
    put_link(sdk / "lib/a.so", "a.so.1");
    SAME(check_links(sdk), size_t(1));
    for (const char *to : {"/usr/lib/a.so", "../../outside", "missing"}) {
        const Path bad = put_link(sdk / "lib/bad", to);
        FAILS(check_links(sdk), to);
        remove_file(bad);
    }
}
