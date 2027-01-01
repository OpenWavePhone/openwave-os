// Makes a runtime tree ready to start: its layout, systemd and the packages, the boot check, settings and the SELinux policy
#include "parts.h"
#include "programs.h"
#include "runtime.h"
#include "selinux.h"
#include "systemd.h"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

namespace {

// Accounts change while the phone runs, so passwd is in /var and /etc only has a link to it.
const std::string accounts = "var/lib/openwave-accounts", passwd_link = "../var/lib/openwave-accounts/passwd";
const Words folders = {"var/log", "var/lib/misc", "var/openwave", "var/openwave/wallpaper", accounts};
const std::vector<std::pair<std::string, std::string>> links = {
    {"var/run", "/run"}, {"var/lock", "/run/lock"}, {"etc/mtab", "/proc/self/mounts"}, {"etc/resolv.conf", "/run/NetworkManager/resolv.conf"}};

const std::vector<std::pair<std::string, std::string>> settings = {
    {"config/display/kms.json", "etc/openwave/kms.json"},
    {"config/network/NetworkManager.conf", "etc/NetworkManager/NetworkManager.conf"},
    {"config/waydroid/zz-openwave-waydroid.conf", "etc/dbus-1/system.d/zz-openwave-waydroid.conf"},
    {"config/waydroid/20-waydroid-unmanaged.conf", "etc/NetworkManager/conf.d/20-waydroid-unmanaged.conf"},
    {"config/udev/70-openwave-drm.rules", "etc/udev/rules.d/70-openwave-drm.rules"},
    {"config/udev/70-openwave-sound.rules", "etc/udev/rules.d/70-openwave-sound.rules"},
    {"config/udev/70-openwave-input.rules", "etc/udev/rules.d/70-openwave-input.rules"},
    {"config/udev/70-openwave-diagnostics.rules", "etc/udev/rules.d/70-openwave-diagnostics.rules"},
    {"config/udev/71-openwave-power-key.rules", "etc/udev/rules.d/71-openwave-power-key.rules"}};

void check_programs(const Path &tree, const std::string &target)
{
    for (const char *name : {"bin/busybox", "bin/sh", "usr/bin/mount", "usr/bin/umount"}) {
        const Path path = guest_path(tree, name);
        if (!is_file(path) || !may_run(path))
            fail(std::string("Missing target prerequisite: /") + name);
        if (elf_machine(path) != machine_of(target))
            fail("Expected an " + cut(target, "-").first + " target ELF: /" + name);
    }
}

void no_links_on_the_way(const Path &tree, const std::string &path)
{
    Path current = tree;
    for (const std::string &part : split(path, '/')) {
        current /= part;
        if (is_link(current))
            fail("Unsafe directory symlink: " + current.string());
        if (present(current) && !is_folder(current))
            fail("Expected runtime directory: " + current.string());
    }
}

std::string read_accounts(const Path &path)
{
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (file < 0)
        fail("Cannot open the account file " + path.string() + ": " + std::strerror(errno));
    struct stat about;
    const bool safe = ::fstat(file, &about) == 0 && S_ISREG(about.st_mode) && about.st_nlink == 1 && !(about.st_mode & 07133)
        && (about.st_uid == 0 || about.st_uid == ::getuid()) && (about.st_gid == 0 || about.st_gid == ::getgid());
    std::string text(1048577, '\0');
    size_t size = 0;
    for (ssize_t got = 1; safe && got > 0 && size < text.size(); size += size_t(std::max<ssize_t>(got, 0)))
        got = ::read(file, text.data() + size, text.size() - size);
    ::close(file);
    if (!safe)
        fail("Unsafe account file: " + path.string());
    text.resize(size);
    if (size > 1048576 || has(text, std::string_view("\0", 1)))
        fail("Invalid account database: " + path.string());
    return text;
}

// The accounts from wherever they are now. Nothing is changed before both places have been checked.
std::string find_accounts(const Path &tree)
{
    no_links_on_the_way(tree, "etc");
    no_links_on_the_way(tree, accounts);
    const Path folder = tree / accounts, passwd = tree / "etc/passwd", file = folder / "passwd";
    if (present(folder)) {
        const struct stat about = information(folder);
        if ((about.st_uid != 0 && about.st_uid != ::getuid()) || (about.st_gid != 0 && about.st_gid != ::getgid()) || (about.st_mode & 07022))
            fail("Wrong owner or permissions on the account directory: " + folder.string());
    }
    if (is_link(file))
        fail("Refusing symlinked account backing: " + file.string());
    std::optional<std::string> moved;
    if (present(file))
        moved = read_accounts(file);
    if (is_link(passwd)) {
        if (link_target(passwd) != passwd_link)
            fail("Unexpected passwd symlink: " + passwd.string());
        if (!moved)
            fail("Passwd symlink has no account backing");
        return *moved;
    }
    if (present(passwd)) {
        const std::string text = read_accounts(passwd);
        if (moved && *moved != text)
            fail("Conflicting passwd and account backing; refusing to replace either");
        return text;
    }
    if (!moved)
        fail("Missing passwd database; stage target accounts first");
    return *moved;
}

void move_accounts(const Path &tree, const std::string &text)
{
    const Path folder = tree / accounts, file = folder / "passwd", passwd = tree / "etc/passwd";
    if (!present(file)) {
        const Path fresh = folder / (".passwd-" + random_name());
        write(fresh, text);
        fs::rename(fresh, file);
    }
    set_mode(file, 0644);
    if (read_accounts(file) != text)
        fail("Account backing changed during migration");
    if (is_link(passwd))
        return;
    const Path link = tree / "etc" / (".passwd-link-" + random_name());
    make_link(passwd_link, link);
    fs::rename(link, passwd);
}

} // namespace

void prepare_layout(const Path &tree)
{
    for (const std::string &folder : folders)
        no_links_on_the_way(tree, folder);
    const std::string text = find_accounts(tree);
    for (const auto &[path, to] : links) {
        if (is_link(tree / path) ? link_target(tree / path) != to : present(tree / path) && (!is_folder(tree / path) || !names_in(tree / path).empty()))
            fail((is_link(tree / path) ? "Unexpected guest symlink: " : "Refusing to replace ") + path);
    }
    for (const std::string &folder : folders) {
        make_folders(tree / folder);
        set_mode(tree / folder, 0755);
    }
    for (const auto &[path, to] : links)
        if (!is_link(tree / path)) {
            remove_tree(tree / path);
            make_link(to, tree / path);
        }
    move_accounts(tree, text);
}

int boot_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool prepare-boot --rootfs FOLDER [--sdk FOLDER] [--target TRIPLE]\n"
                           "Makes a runtime tree that is already put together ready to start.");
    const Path given = options.needed("--rootfs"), sdk = existing(options.value("--sdk", variable("OPENWAVE_SDK", root() / "toolchain")));
    const std::string target = options.value("--target", default_target);
    options.rest(0, 0);
    if (is_link(given))
        fail("Refusing symlinked runtime root: " + given.string());
    const Path tree = existing(given);
    if (!is_folder(tree))
        fail("Runtime root is not a directory: " + tree.string());
    check_programs(tree, target);
    verify_mesa_runtime(tree);
    prepare_layout(tree);

    const Path output = Path(variable("OPENWAVE_BOOT_BUILD", root() / "out/boot-build")) / target;
    make_folders(output);
    Path sysroot = sdk / "sysroot" / target;
    if (const std::string other = variable("OPENWAVE_SYSTEMD_SYSROOT"); !is_folder(sysroot) && !other.empty())
        sysroot = existing(other);
    run({.words = {sdk / "bin/clang", "--target=" + target, "--sysroot=" + sysroot.string(), "-O2", "-Wall", "-Wextra", "-Werror",
                   "-I" + (root() / "userspace/security/selinux").string(), root() / "userspace/boot/runtime-check.c", "-lselinux", "-o",
                   output / "openwave-runtime-check"}});

    Stages stages = usual_stages();
    const Path services = variable("OPENWAVE_RUNTIME_STAGE", root() / "out/staging" / target / "userspace");
    if (is_folder(services / "System/Services"))
        stages.services = services;
    stages.systemd = variable("OPENWAVE_SYSTEMD_STAGE", stages.systemd);
    stages.dbus = variable("OPENWAVE_DBUS_STAGE", stages.dbus);
    stages.sysroot = variable("OPENWAVE_SYSTEMD_SYSROOT", stages.sysroot);
    stages.packages = variable("OPENWAVE_RPM_DIR", root() / "out/rpms" / target);
    if (files_like(stages.packages, "openwave-*.rpm").empty())
        fail("No OpenWave system packages in " + stages.packages.string() + "; run scripts/openwave-tool build-rpms");
    stage_systemd(tree, stages);
    build_policy(sdk, target, output / "stage", output / "policy");

    std::vector<std::pair<Path, std::string>> files = {{output / "openwave-runtime-check", "System/Services/openwave-runtime-check"},
                                                       {tree / "usr/bin/busybox", "usr/share/openwave/diagshell/bin/busybox"}};
    for (const auto &[from, to] : settings)
        files.emplace_back(root() / from, to);
    for (const auto &[from, to] : files) {
        const Path path = tree / to, fresh = path.string() + ".new";
        if (guest_path(tree, to) != path)
            fail("Refusing symlinked boot destination: " + path.string());
        make_folders(path.parent_path());
        write(fresh, read(from));
        set_mode(fresh, starts(to, "etc/") ? 0644 : 0755);
        fs::rename(fresh, path);
    }
    prepare_policy_folders(tree);
    copy_tree(output / "stage/etc/selinux", tree / "etc/selinux", false);
    remove_old_policies(tree / "etc/selinux/openwave/policy");
    verify_policy(tree, target);
    const size_t aliases = library_aliases(tree, target).size();
    say("Loader defaults: " + std::to_string(aliases) + " aliases added; " + std::to_string(verify_core_loader(tree, target))
        + " core ELF programs checked");
    return 0;
}
