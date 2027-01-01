// What belongs in the runtime tree, and what assemble-rootfs corrects in it
#include "check.h"

#include "../digest.h"
#include "../programs.h"
#include "../rootfs.h"
#include "../selinux.h"

#include <set>

#include <sys/stat.h>

namespace {

const std::string intel = "x86_64-unknown-openwave", arm = "aarch64-unknown-openwave";
const std::string contexts = "etc/selinux/openwave/contexts/files/file_contexts";

std::string program_for(int machine)
{
    std::string header = std::string("\x7f" "ELF\x02\x01\x01", 7) + std::string(9, '\0') + std::string("\x03\0", 2) + char(machine);
    return header + std::string(64 - header.size(), '\0');
}

bool belongs(const std::string &path)
{
    return runtime_path(path, root() / "toolchain/sysroot" / intel);
}

class Mask {
public:
    explicit Mask(mode_t mask) : before(::umask(mask)) {}
    ~Mask() { ::umask(before); }

private:
    const mode_t before;
};

} // namespace

TEST(python_has_one_working_name)
{
    const TemporaryFolder folder;
    const Path &tree = folder.path;
    put(tree / "usr/bin/waydroid", "#!/usr/bin/env python3\n");
    const Path program = put(tree / "usr/bin/python3.14", program_for(x86_64_machine), 0755);
    put_link(tree / "bin", "usr/bin");
    put(tree / "usr/bin/busybox", program_for(x86_64_machine));
    put(tree / "usr/lib64/python3.14/encodings/__init__.py");
    put_link(tree / "usr/bin/python3", "python3.12");
    normalize_python(tree);
    SAME(link_target(tree / "usr/bin/python3"), "python3.14");
    SAME(link_target(tree / "usr/bin/env"), "busybox");
    normalize_python(tree);
    remove_file(program);
    FAILS(normalize_python(tree), "executable");
}

TEST(modes_of_trusted_files_do_not_depend_on_this_computer)
{
    const Words folders = {"etc", "etc/openwave", "etc/dbus-1", "etc/selinux", "etc/selinux/openwave", "etc/selinux/openwave/policy",
                           "etc/selinux/openwave/contexts", "etc/selinux/openwave/contexts/files"};
    const Words files = {"etc/openwave/appd.conf", "etc/dbus-1/system.conf", "etc/selinux/config", policy_file(), contexts};
    for (const mode_t mask : {0022, 0002}) {
        const Mask now(mask);
        const TemporaryFolder folder;
        for (const std::string &file : files)
            put(folder.path / file, "settings\n", 0666);
        for (const std::string &name : folders)
            set_mode(folder.path / name, 0775);
        normalize_trusted_files(folder.path);
        for (const std::string &name : folders)
            SAME(name + " " + octal(mode_of(folder.path / name)), name + " 755");
        for (const std::string &file : files)
            SAME(file + " " + octal(mode_of(folder.path / file)), file + " 644");

        prepare_policy_folders(folder.path / "stage");
        for (const std::string &name : folders)
            if (name == "etc" || has(name, "selinux"))
                SAME(name + " " + octal(mode_of(folder.path / "stage" / name)), name + " 755");
    }
}

TEST(trusted_files_are_not_behind_links)
{
    const TemporaryFolder folder;
    make_folders(folder.path / "outside");
    make_folders(folder.path / "root/etc");
    put_link(folder.path / "root/etc/openwave", folder.path / "outside");
    FAILS(normalize_trusted_files(folder.path / "root"), "Symlink");
}

TEST(only_runtime_files_belong_on_the_phone)
{
    for (const char *path : {"usr/bin/python3", "usr/bin/python3.14", "usr/lib/python3.14/json/__init__.py",
                             "usr/lib64/python3.14/lib-dynload/_ssl.cpython-314-x86_64-linux-gnu.so", "sbin/ip", "usr/sbin/iptables",
                             "usr/sbin/iptables-apply", "usr/sbin/iptables-legacy", "usr/sbin/iptables-restore", "usr/sbin/iptables-save",
                             "usr/sbin/xtables-legacy-multi", "usr/sbin/ip6tables", "usr/sbin/ip6tables-legacy", "usr/sbin/ip6tables-restore",
                             "usr/sbin/ip6tables-save"})
        SAME(std::string(path) + (belongs(path) ? " yes" : " no"), std::string(path) + " yes");
    // Development files, the separate Android package, and the sysroot's copy of phoc's libraries
    for (const char *path : {"usr/bin/python3.14-config", "usr/include/python3.14/Python.h", "usr/bin/lxc-start", "usr/bin/lxc-stop",
                             "usr/bin/lxc-info", "usr/bin/lxc-attach", "usr/bin/lxc-checkconfig", "usr/bin/lxc-create", "usr/bin/lxc-execute",
                             "usr/sbin/init.lxc", "usr/sbin/dnsmasq", "usr/bin/waydroid", "usr/share/lxc/config/default.conf",
                             "usr/lib/waydroid/waydroid.py", "usr/lib64/liblxc.so.1", "usr/lib64/libgbinder.so.1.1.54",
                             "usr/lib64/python3.14/site-packages/gbinder.cpython-314-x86_64-linux-gnu.so",
                             "usr/share/waydroid-extra/images/system.img", "System/Services/waydroidd", "etc/local.d/zy-openwave-android.start",
                             "usr/share/dbus-1/system-services/id.waydro.Container.service", "usr/share/icons/hicolor/512x512/apps/waydroid.png",
                             "usr/lib/waydroid/tools/services/openwave_android_provider.py",
                             "usr/lib/waydroid/tools/services/__pycache__/user_manager.cpython-314.pyc", "usr/phoc/lib/libinput.so.10"})
        SAME(std::string(path) + (belongs(path) ? " yes" : " no"), std::string(path) + " no");
}

TEST(each_file_comes_from_the_right_place)
{
    for (const std::string &path : {policy_file(), std::string("etc/selinux/config")}) {
        CHECK(allowed_from(Origin::base, path));
        CHECK(!allowed_from(Origin::sysroot, path));
        CHECK(!allowed_from(Origin::stage, path));
    }
    CHECK(allowed_from(Origin::stage, "usr/lib64/libselinux.so.1"));
    const std::string launcher = "usr/libexec/wpe-webkit-2.0/WPENetworkProcess";
    CHECK(!allowed_from(Origin::base, launcher));
    CHECK(!allowed_from(Origin::sysroot, launcher));
    CHECK(allowed_from(Origin::stage, launcher));
}

TEST(a_staged_policy_replaces_the_old_one)
{
    const TemporaryFolder folder;
    const Path tree = folder.path / "tree", stage = folder.path / "stage", policies = "etc/selinux/openwave/policy";
    put(tree / policies / "policy.31", "old");
    put(tree / policies / "policy.99", "old");
    put(tree / contexts, "old contexts");
    put(tree / "etc/selinux/config", "old config");
    const std::vector<std::pair<std::string, std::string>> files = {
        {policy_file(), "new policy"}, {contexts, "new contexts"}, {"etc/selinux/openwave/build-manifest.json", "{}"}, {"etc/selinux/config", "new config"}};
    for (const auto &[file, text] : files)
        put(stage / file, text);
    CHECK(install_policy(tree, stage));
    SAME(names_in(tree / policies), (Words{policy_name()}));
    for (const auto &[file, text] : files)
        SAME(read(tree / file), text);
}

TEST(without_a_staged_policy_the_old_one_stays)
{
    const TemporaryFolder folder;
    const Path kept = put(folder.path / "tree/etc/selinux/openwave/policy/policy.35", "base");
    make_folders(folder.path / "stage");
    CHECK(!install_policy(folder.path / "tree", folder.path / "stage"));
    SAME(read(kept), "base");
}

TEST(half_a_policy_is_refused)
{
    const TemporaryFolder folder;
    const Path tree = folder.path / "tree", policy = put(folder.path / "stage" / policy_file(), "only the policy");
    make_folders(tree);
    FAILS(install_policy(tree, folder.path / "stage"), "missing or not a regular file");
    remove_file(policy);
    put_link(policy, put(folder.path / "elsewhere", "x"));
    FAILS(install_policy(tree, folder.path / "stage"), "missing or not a regular file");
}

TEST(programs_for_another_processor_are_noticed)
{
    const TemporaryFolder folder;
    const Path one = put(folder.path / "intel", program_for(x86_64_machine)), other = put(folder.path / "arm", program_for(arm64_machine));
    const Path script = put(folder.path / "script", "#!/bin/sh\n"), linked = put_link(folder.path / "link", "intel");
    for (const auto &[target, foreign] : {std::pair{arm, one}, std::pair{intel, other}})
        for (const Path &path : {one, other, script, linked})
            SAME(foreign_program(path, target), path == foreign);
    Json changed = Json::object();
    FAILS(needed_libraries(one, arm, folder.path, folder.path, changed), "Wrong ELF architecture");
}

TEST(staged_programs_follow_a_linked_folder)
{
    const TemporaryFolder folder;
    Resources resources;
    resources.set("bin", put_link(folder.path / "bin", "usr/bin"));
    resources.set("usr/bin/env", "/base/usr/bin/env");
    resources.set("bin/busybox", "/stage/bin/busybox");
    resources.set("bin/env", "/stage/bin/env");
    follow_folder_links(resources, {"bin"});
    SAME(resources.at("usr/bin/busybox"), Path("/stage/bin/busybox"));
    SAME(resources.at("usr/bin/env"), Path("/base/usr/bin/env"));
}

TEST(graphics_libraries_match_their_build)
{
    const TemporaryFolder folder;
    const Path &tree = folder.path;
    const auto record = [&](const std::string &left_out) {
        Json text = Json::object(), sums = Json::object();
        text["platforms"] = left_out == "platforms" ? Words{} : Words{"wayland"};
        text["drivers"] = left_out == "drivers" ? Words{"softpipe"} : Words{"virgl", "softpipe"};
        text["bind_wayland_display"] = left_out != "display";
        for (const std::string &library : mesa_libraries)
            sums[library] = sha256(library);
        text["libraries"] = left_out == "libraries" ? Json::object() : sums;
        put(tree / mesa_record, text.dump());
        return text;
    };
    for (const std::string &library : mesa_libraries)
        put(tree / library, library);
    const Json good = record("");
    CHECK(verify_mesa_runtime(tree) == good);
    for (const char *part : {"platforms", "drivers", "display", "libraries"}) {
        record(part);
        FAILS(verify_mesa_runtime(tree), "");
    }
    record("");
    const Path library = put(tree / mesa_libraries[0], "an older build");
    FAILS(verify_mesa_runtime(tree), "differs");
    remove_file(library);
    put_link(library, "/bin/sh");
    FAILS(verify_mesa_runtime(tree), "escapes");
    remove_file(tree / mesa_record);
    FAILS(verify_mesa_runtime(tree), "Missing");
}

TEST(private_libraries_belong_to_their_programs)
{
    const Words hybris = {"usr/lib64/hybris"}, shell = {"System/Applications/com.openwave.shell/lib", "System/Applications/com.openwave.shell/lib64"};
    for (const auto &[path, folders] : std::vector<std::pair<std::string, Words>>{
             {"usr/lib64/hybris/libEGL.so.1.0.0", hybris},
             {"usr/lib64/hybris/libhybris/linker/q.so", hybris},
             {"usr/plugins/platforms/libhwcomposer.so", hybris},
             {"usr/plugins/platforms/libqeglfs.so", {}},
             {"usr/lib64/libEGL.so.1.0.0", {}},
             {"usr/bin/gsettings", {}},
             {"usr/lib64/hybris-other/lib.so", {}},
             {"System/Applications/com.openwave.shell/bin/ocean-launcher", shell},
             {"System/Applications/com.openwave.shell/bin/phoc", shell},
             {"System/Applications/com.openwave.shell/lib64/libinput.so.10", shell},
             {"Applications/org.example/bin/a", {"Applications/org.example/lib", "Applications/org.example/lib64"}}})
        SAME(path + " " + shown(private_libraries(path)), path + " " + shown(folders));
}

TEST(only_images_with_the_android_container_get_its_folders)
{
    const TemporaryFolder folder;
    SAME(container_mount_points(folder.path), Words{});
    put(folder.path / container_settings, read(root() / "config/display/android-container.conf"));
    SAME(sorted(container_mount_points(folder.path)), (Words{"apex", "linkerconfig", "odm", "product", "system", "system_ext", "vendor"}));
}

TEST(every_sim_slot_has_its_own_path)
{
    Words slots;
    std::map<std::string, std::string> paths;
    std::string section;
    for (const std::string &line : lines(read(root() / "config/telephony/binder.conf"))) {
        const auto [name, value] = cut(line, "=");
        if (starts(line, "["))
            section = strip(line, "[] \t");
        else if (section == "Settings" && strip(name) == "ExpectSlots")
            slots = split(value, ',');
        else if (strip(name) == "path")
            paths[section] = strip(value);
    }
    CHECK(!slots.empty());
    std::set<std::string> different;
    for (const std::string &slot : slots) {
        CHECK(paths.count(strip(slot)));
        different.insert(paths.at(strip(slot)));
    }
    SAME(different.size(), slots.size());
}
