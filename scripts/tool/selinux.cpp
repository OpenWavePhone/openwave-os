#include "selinux.h"

#include "commands.h"

#include "digest.h"
#include "json.h"

#include <algorithm>
#include <set>

namespace {

const Path source = root() / "userspace/security/selinux";
const Path sepol = root() / "third_party/libsepol-3.11";
constexpr const char *contexts_file = "contexts/files/file_contexts";

// A service with security rules of its own: openwave_NAME_t, started from PATH by programs with the types in FROM
struct Service {
    std::string name, path;
    Words from;
};

const Words by_system = {"openwave_system_t"}, by_appd = {"openwave_appd_t"}, by_either = {"openwave_system_t", "openwave_appd_t"},
            by_shell = {"openwave_diagshell_t"};

const std::vector<Service> own_services = {
    {"appd", "/System/Services/com.openwave.appd/bin/appd", by_either},
    {"promptd", "/System/Services/com.openwave.promptd/bin/promptd", by_either},
    {"keyboard", "/System/Services/com.openwave.keyboard/bin/openwave-keyboard", by_system},
    {"permissiond", "/System/Services/com.openwave.permissiond/bin/permissiond", by_either},
    {"portal", "/System/Services/openwave-portal", by_either},
    {"xdg_portal", "/System/Services/xdg-desktop-portal-openwave", by_either},
    {"wallpaper", "/System/Services/wallpaperagentd", by_either},
    {"time", "/System/Services/timed", by_either},
    {"power", "/System/Services/powerd", by_system},
    {"connectivity", "/System/Services/connectivityd", by_either},
    {"audio", "/System/Services/audiod", by_either},
    {"camera", "/System/Services/camerad", by_system},
    {"contacts", "/System/Services/contactsd", by_system},
    {"logger", "/System/Services/loggerd", by_system},
    {"diagnostics", "/System/Services/diagbridge", by_system},
    {"diagshell", "/usr/share/openwave/diagshell/bin/diagshell", by_system},
    {"diaglogs", "/usr/share/openwave/diagshell/bin/loggerctl", by_shell},
    {"diaghalf", "/usr/share/openwave/diagshell/bin/halfctl", by_shell},
    {"shell", "/System/Applications/com.openwave.shell/bin/ocean-launcher", by_either},
    {"settings", "/System/Applications/com.openwave.settings/bin/ocean-settings", by_either},
    {"files", "/System/Applications/com.openwave.files/bin/ocean-files", by_either},
    {"unarchiver", "/System/Applications/com.openwave.unarchiver/bin/ocean-unarchiver", by_appd},
    {"trash", "/System/Services/openwave-trash", by_appd},
    {"dbus", "/usr/bin/dbus-daemon", by_either},
    {"udev", "/usr/sbin/udevd", by_system},
    {"networkmanager", "/usr/sbin/NetworkManager", by_system},
    {"iwd", "/usr/libexec/iwd", by_system},
    {"bluetooth", "/usr/libexec/bluetooth/bluetoothd", by_system},
    {"pipewire", "/usr/bin/pipewire", by_system},
    {"wireplumber", "/usr/bin/wireplumber", by_system},
    {"avahi", "/usr/sbin/avahi-daemon", by_system},
    {"waydroid_manager", "/Applications/org.openwave.androidsupport/libexec/waydroidd", {"openwave_system_t", "openwave_dbus_t"}},
    {"waydroid_launcher", "/System/Services/waydroidd-launcher", {"openwave_dbus_t"}},
    {"waydroid_helper", "/System/Services/waydroid-privd", {"openwave_dbus_t", "openwave_system_t"}},
};

// Folders that OPENWAVE_POLICY_EXTENSIONS names, with a colon between them. Each can add services without a change in
// this tree: domains.json ({name: {"path": ..., "from": [...]}}), file_contexts and any number of *.cil files.
std::vector<Path> extensions()
{
    std::vector<Path> folders;
    for (const std::string &folder : split(variable("OPENWAVE_POLICY_EXTENSIONS"), ':'))
        if (!folder.empty())
            folders.push_back(existing(folder));
    return folders;
}

std::vector<Service> services()
{
    std::vector<Service> all = own_services;
    for (const Path &folder : extensions()) {
        if (!is_file(folder / "domains.json"))
            continue;
        for (const auto &[name, entry] : Json::parse(read(folder / "domains.json")).members) {
            if (std::any_of(all.begin(), all.end(), [&](const Service &each) { return each.name == name; }))
                fail("Policy extension " + folder.string() + " redefines the service domain " + name);
            all.push_back({name, entry.word("path"), entry.words("from")});
        }
    }
    return all;
}

struct Rules {
    std::string services, contexts;
};

Rules rules()
{
    Rules made{{}, read(source / "file_contexts")};
    for (const Path &folder : extensions())
        if (is_file(folder / "file_contexts"))
            made.contexts += read(folder / "file_contexts");
    for (const Service &service : services()) {
        const std::string domain = "openwave_" + service.name + "_t", entry = "openwave_" + service.name + "_exec_t";
        made.services += "(type " + domain + ")\n(type " + entry + ")\n";
        for (const std::string &from : service.from)
            made.services += "(typetransition " + from + " " + entry + " process " + domain + ")\n";
        if (!starts(service.name, "waydroid_")) {
            made.services += "(allow " + domain + " " + entry + " (file (read open getattr map execute entrypoint execute_no_trans)))\n";
            for (const std::string &from : service.from)
                made.services += "(allow " + from + " " + entry + " (file (read open getattr map execute)))\n"
                    + "(allow " + from + " " + domain + " (process (transition)))\n";
        }
        made.contexts += replace(service.path, ".", "\\.") + " system_u:object_r:" + entry + ":s0\n";
    }
    made.contexts += "/usr/bin/udevadm system_u:object_r:openwave_udev_exec_t:s0\n";
    const std::string identity =
        "/System/Services/openwave-register-service-identity system_u:object_r:openwave_service_identity_exec_t:s0";
    if (!one_of(identity, lines(made.contexts)))
        made.contexts += identity + "\n";
    return made;
}

// Every file that the policy is made from, with its checksum
Json inputs()
{
    std::set<Path> paths = {root() / "scripts/tool/selinux.cpp", source / "compile-policy.c", source / "policy-version",
                            source / "kernel-policy.c", source / "openwave.cil", source / "file_contexts", source / "config",
                            source / "tests/inspect_qa_policy.c", source / "tests/file-labels.c", source / "tests/file-labels.txt",
                            source / "tests/service-labels.txt", sepol / "VERSION", sepol / "Makefile"};
    std::erase_if(paths, [](const Path &path) { return path.parent_path() == sepol && !is_file(path); });
    for (const Path &folder : extensions())
        for (const std::string &name : names_in(folder))
            if (is_file(folder / name) && (ends(name, ".cil") || name == "domains.json" || name == "file_contexts"))
                paths.insert(folder / name);
    for (const Path &path : files_like(root() / "linux/security/selinux/include", "*.h"))
        paths.insert(path);
    for (const char *part : {"src", "include", "cil"})
        for (const Path &path : everything_in(sepol / part))
            if (is_file(path) && (one_of(path.extension().string(), {".c", ".h", ".inc", ".in", ".mk"})
                                  || one_of(path.filename().string(), {"Makefile", "Kbuild"})))
                paths.insert(path);
    Json sums = Json::object();
    for (const Path &path : paths)
        sums.members.emplace_back(below(path, root()) ? path_below(path, root()) : path.string(), sha256_of_file(path));
    return sums;
}

void refuse_other_contexts(const Path &tree)
{
    Words names;
    for (const Path &path : files_like(tree / "etc/selinux/openwave/contexts/files", "file_contexts*"))
        if (path.filename() != "file_contexts")
            names.push_back(path.filename());
    if (!names.empty())
        fail("Unsupported file_contexts companions: " + join(names, ", "));
}

} // namespace

int policy_version()
{
    const Path file = source / "policy-version";
    const std::string text = strip(read(file));
    if (!is_number(text) || text.size() > 3 || std::stoi(text) < 15 || std::stoi(text) > 35)
        fail("Invalid SELinux policy version " + text + " in " + file.string());
    return std::stoi(text);
}

std::string policy_name()
{
    return "policy." + std::to_string(policy_version());
}

std::string policy_file()
{
    return "etc/selinux/openwave/policy/" + policy_name();
}

void remove_old_policies(const Path &folder)
{
    for (const Path &path : files_like(folder, "policy.*"))
        if (path.filename() != policy_name())
            remove_file(path);
}

void prepare_policy_folders(const Path &tree)
{
    for (const char *name : {"etc", "etc/selinux", "etc/selinux/openwave", "etc/selinux/openwave/policy", "etc/selinux/openwave/contexts",
                             "etc/selinux/openwave/contexts/files"}) {
        const Path folder = tree / name;
        if (is_link(folder))
            fail("Refusing symlink in SELinux policy staging path: " + folder.string());
        make_folders(folder);
        set_mode(folder, 0755);
    }
    refuse_other_contexts(tree);
    for (const std::string &name : {std::string("etc/selinux/config"), policy_file(), std::string("etc/selinux/openwave/contexts/files/file_contexts"),
                                    std::string("etc/selinux/openwave/build-manifest.json")})
        if (is_link(tree / name))
            fail("Refusing symlinked SELinux artifact: " + (tree / name).string());
}

void build_policy(const Path &sdk, const std::string &target, const Path &stage, const Path &work)
{
    Path sysroot = sdk / "sysroot" / target;
    if (!is_folder(sysroot))
        sysroot = variable("OPENWAVE_SYSTEMD_SYSROOT", sysroot);
    for (const char *name : {"libselinux.so.1", "libsepol.so.2"})
        if (!is_file(sysroot / "usr/lib64" / name))
            fail("Missing target SELinux libraries: run ./build-openwave selinux first");
    if (!is_file(sepol / "src/Makefile"))
        fail("Missing SELinux sources: run scripts/openwave-tool sync-sources first");
    make_folders(work);
    remove_file(work / "build-manifest.json");

    // The compiler for policies runs here, so nothing of the target's settings may reach it.
    const Path native = work / "host-libsepol";
    remove_tree(native);
    copy_tree(sepol, native, false);
    const Words without = {"CC",       "CXX",   "AR",             "LD",           "CFLAGS",    "CXXFLAGS", "CPPFLAGS",
                           "LDFLAGS", "CPATH", "C_INCLUDE_PATH", "LIBRARY_PATH", "MAKEFLAGS", "MFLAGS"};
    const std::string cc = variable("OPENWAVE_HOST_CC", "/usr/bin/cc");
    run({.words = {"make", "-C", native / "src", "-j", variable("OPENWAVE_BUILD_JOBS", "4"), "CC=" + cc, "AR=/usr/bin/ar",
                   "RANLIB=/usr/bin/ranlib", "CFLAGS=-O2 -fPIC", "CPPFLAGS=", "LDFLAGS=", "DISABLE_SHARED=y"},
         .without = without});
    const auto compile = [&](const Words &words, const Path &program) {
        Words all = {cc, "-O2", "-Wall", "-Wextra", "-Werror"};
        all.insert(all.end(), words.begin(), words.end());
        all.insert(all.end(), {"-o", program});
        run({.words = all, .without = without});
    };
    const std::string headers = native / "include", library = native / "src/libsepol.a";
    compile({"-I", headers, "-I", native / "cil/include", source / "compile-policy.c", library}, work / "compile-policy");
    compile({"-I", root() / "linux/security/selinux/include", source / "kernel-policy.c"}, work / "kernel-policy");
    compile({"-I", headers, source / "tests/inspect_qa_policy.c", library}, work / "inspect-qa-policy");
    compile({source / "tests/file-labels.c", "-ldl"}, work / "file-labels");

    const Path kernel = work / "kernel.cil", kernel_new = work / "kernel.cil.tmp", services = work / "services.cil";
    run({.words = {work / "kernel-policy"}, .output = kernel_new});
    fs::rename(kernel_new, kernel);
    const Rules made = rules();
    write_if_changed(services, made.services);

    const Path policy = work / policy_name(), fresh = work / "policy.tmp";
    Words words = {work / "compile-policy", fresh, std::to_string(policy_version()), kernel, services, source / "openwave.cil"};
    for (const Path &folder : extensions())
        for (const Path &path : files_like(folder, "*.cil"))
            words.push_back(path);
    run({.words = words});
    fs::rename(fresh, policy);
    run({.words = {work / "inspect-qa-policy", policy}});
    {
        const TemporaryFolder folder("context-check-", work);
        write(folder.path / "file_contexts", made.contexts);
        run({.words = {work / "file-labels", folder.path / "file_contexts", source / "tests/file-labels.txt", source / "tests/service-labels.txt"}});
    }

    const Json manifest = Json::object({{"schema", 1},
                                        {"target", target},
                                        {"inputs", inputs()},
                                        {"services_cil_sha256", sha256_of_file(services)},
                                        {"kernel_cil_sha256", sha256_of_file(kernel)},
                                        {"policy_version", policy_version()},
                                        {"policy_sha256", sha256_of_file(policy)},
                                        {"contexts_sha256", sha256(made.contexts)},
                                        {"config_sha256", sha256_of_file(source / "config")}});
    write_if_changed(work / "build-manifest.json", manifest.dump(2, true) + "\n");

    prepare_policy_folders(stage);
    const Path to = stage / "etc/selinux/openwave";
    copy_over(policy, to / "policy" / policy_name());
    remove_old_policies(to / "policy");
    write_if_changed(to / contexts_file, made.contexts);
    copy_over(source / "config", stage / "etc/selinux/config");
    copy_over(work / "build-manifest.json", to / "build-manifest.json");
    for (const Path &path : {to / "policy" / policy_name(), to / contexts_file, stage / "etc/selinux/config", to / "build-manifest.json"})
        set_mode(path, 0644);
    say("OpenWave SELinux policy compiled and staged for " + target + ": " + to.string());
}

void verify_policy(const Path &tree, const std::string &target)
{
    refuse_other_contexts(tree);
    const Path folder = tree / "etc/selinux/openwave";
    const Json manifest = Json::parse(read(folder / "build-manifest.json"));
    const Json *known = manifest.find("inputs");
    if (manifest.word("target") != target || !known || !(*known == inputs()))
        fail("Stale SELinux policy inputs: rebuild policy before packing");
    for (const auto &[name, file] : std::map<std::string, Path>{{"policy", folder / "policy" / policy_name()},
                                                                {"contexts", folder / contexts_file},
                                                                {"config", tree / "etc/selinux/config"}})
        if (sha256_of_file(file) != manifest.word(name + "_sha256"))
            fail("Stale or modified staged SELinux " + name);
    say("Verified current SELinux sources, policy, contexts, and configuration");
}

int selinux_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool selinux --sdk FOLDER --target TRIPLE --stage FOLDER (--output FOLDER | --verify-only)\n"
                           "Compiles the security policy and puts it into the stage, or checks the one that is there.");
    const Path sdk = real(options.needed("--sdk")), stage = real(options.needed("--stage"));
    const std::string triple = options.needed("--target"), output = options.value("--output");
    const bool only_verify = options.flag("--verify-only");
    options.rest(0, 0);
    if (only_verify)
        verify_policy(stage, triple);
    else if (output.empty())
        options.refuse("--output is missing");
    else
        build_policy(sdk, triple, stage, real(output));
    return 0;
}
