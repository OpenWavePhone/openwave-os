// openwave-tool: the steps of OpenWave's build that are more than a few shell commands
#include "commands.h"

#include <cstdio>

namespace {

struct Entry {
    const char *name;
    int (*start)(const Words &);
    const char *about;
};
const Entry entries[] = {
    {"build", build_command, "what ./build-openwave starts: GN and Ninja, with a display of what they do"},
    {"assemble-rootfs", assemble_command, "put the phone's runtime tree together"},
    {"prepare-boot", boot_command, "make that tree ready to start: systemd, packages, settings, SELinux policy"},
    {"stage-systemd", stage_command, "only the systemd part of it"},
    {"validate-rootfs", validate_command, "check a tree that is ready to start"},
    {"selinux", selinux_command, "compile, install or check the SELinux policy"},
    {"build-rpms", build_packages_command, "compile OpenWave's packages"},
    {"install-rpms", install_command, "install them into a tree"},
    {"split-rootfs", split_command, "split a tree into the system disk's and the user disk's"},
    {"image-owners", owners_command, "set the file owners for an image, inside fakeroot"},
    {"label-ext4", label_command, "write the SELinux labels into a copy of an image"},
    {"test-boot", boot_test_command, "start an image in QEMU without changing it"},
    {"test-appdeploy", apps_test_command, "install, start and remove apps in QEMU"},
    {"sync-sources", sources_command, "get the submodules and the pinned third-party sources"},
    {"make-sounds", sounds_command, "make the sounds of the interface"},
    {"export-sdk", export_command, "put the compiler, Qt and OpenWave's libraries into toolchain/"},
    {"os-sdk", os_sdk_command, "make the copy of it in out/os-sdk, for building the system"},
    {"pack-sdk", pack_command, "pack an SDK that works in any folder"},
    {"compose-tables", compose_command, "put the tables for typing accents into a sysroot"},
    {"bundle-manifest", bundle_command, "make the manifest and the desktop entry of an app"},
    {"configure-cmake", configure_command, "run CMake, starting over if the folder is from another SDK"},

    // For the GN build in build/
    {"fetch-source", fetch_command, "download a pinned source and unpack it"},
    {"patch-source", patch_command, "copy a source and apply OpenWave's patches to the copy"},
    {"external-build", external_command, "configure, build and install a project with its own build system"},
    {"merge-trees", merge_command, "copy several trees into one"},
    {"install-files", files_command, "fill a stage with single files"},
    {"sdk-headers", headers_command, "link the headers of OpenWave's libraries into one folder"},
    {"policy-stage", policy_stage_command, "compile the SELinux policy into a stage"},
    {"mesa-record", mesa_command, "write down how Mesa was built"},
    {"build-rpm", build_rpm_command, "make one package of files that are built already"},
    {"kernel", kernel_command, "patch, configure and build the kernel, and install its modules"},
    {"verify-compiler", verify_compiler_command, "check the compiler"},
    {"verify-sysroot", verify_sysroot_command, "check a sysroot"},
    {"check-provides", provides_command, "check that a build installed what it promised"},
    {"install-prebuilt", install_prebuilt_command, "unpack a pinned compiler that is built already"},
    {"prebuilt-path", prebuilt_path_command, "show the folder of such a compiler"},
    {"verify-kernel-compiler", verify_kernel_compiler_command, "check the compiler for the kernel"},
};

int show_commands(FILE *to)
{
    std::fputs("Usage: scripts/openwave-tool COMMAND [OPTIONS]\n\n", to);
    for (const Entry &entry : entries)
        std::fprintf(to, "  %-22s %s\n", entry.name, entry.about);
    std::fprintf(to, "  %-22s %s\n", "check", "run the tests of these commands, or only those with the given words in their name");
    std::fputs("\nCOMMAND --help shows a command's options.\n", to);
    return to == stdout ? 0 : 2;
}

} // namespace

int main(int count, char **given)
{
    limit_memory(1024); // a mistake in here must not take the whole computer's memory
    Words words(given + 1, given + count);
    if (words.empty())
        return show_commands(stderr);
    const std::string name = words.front();
    words.erase(words.begin());
    if (name == "--help" || name == "-h" || name == "help")
        return show_commands(stdout);
    for (const Entry &entry : entries) {
        if (name != entry.name)
            continue;
        try {
            return entry.start(words);
        } catch (const Leave &leave) {
            return leave.code;
        } catch (const WrongUsage &problem) {
            std::fflush(stdout);
            std::fprintf(stderr, "%s\n", problem.what());
            return 2;
        } catch (const std::exception &problem) {
            std::fflush(stdout);
            std::fprintf(stderr, "ERROR: %s\n", problem.what());
            return 1;
        }
    }
    std::fprintf(stderr, "There is no command %s.\n", name.c_str());
    return show_commands(stderr);
}
