#include "systemd.h"

#include "json.h"
#include "packages.h"

#include <algorithm>
#include <deque>
#include <set>

namespace {

const Words dbus_files = {
    "usr/lib64/libdbus-1.so.3.38.3", "usr/bin/dbus-daemon", "usr/bin/dbus-send", "usr/bin/dbus-monitor", "usr/bin/dbus-run-session",
    "usr/bin/dbus-update-activation-environment", "usr/bin/dbus-uuidgen", "usr/lib/tmpfiles.d/dbus.conf",
    "usr/lib/systemd/system/dbus.service", "usr/lib/systemd/system/dbus.socket",
    "usr/lib/systemd/system/multi-user.target.wants/dbus.service", "usr/lib/systemd/system/sockets.target.wants/dbus.socket",
    "usr/lib/systemd/user/dbus.service", "usr/lib/systemd/user/dbus.socket", "usr/lib/systemd/user/sockets.target.wants/dbus.socket"};
const Words sysroot_libraries = {"libopenwave-identity.so*", "libopenwave-prompts.so*", "libopenwave-filechooser.so*", "libseccomp.so.2*",
                                 "libpam.so.0*", "libpam_misc.so.0*", "libpamc.so.0*", "libcrypt.so.1*", "libpcre2-8.so.0*"};
const Words left_out_beginnings = {"usr/include", "usr/share/doc", "usr/share/bash-completion", "usr/share/zsh", "usr/share/polkit-1",
                                   "usr/lib64/pkgconfig", "usr/share/pkgconfig", "usr/lib64/cmake"};
const Words left_out_endings = {".a", ".la", ".pc"};
const Words left_out = {
    "usr/lib/tmpfiles.d/home.conf", "usr/lib/tmpfiles.d/x11.conf", "usr/lib/tmpfiles.d/legacy.conf", "usr/lib/tmpfiles.d/provision.conf",
    "usr/lib/tmpfiles.d/root.conf", "usr/lib/tmpfiles.d/20-systemd-ssh-generator.conf", "usr/lib/tmpfiles.d/20-systemd-osc-context.conf",
    "usr/lib/tmpfiles.d/20-systemd-shell-extra.conf", "usr/lib/tmpfiles.d/etc.conf", "usr/lib/sysctl.d/50-default.conf",
    "usr/lib/sysctl.d/50-pid-max.conf", "usr/lib/sysctl.d/50-coredump.conf", "usr/lib/tmpfiles.d/credstore.conf",
    "usr/lib/tmpfiles.d/20-systemd-userdb.conf", "usr/lib/systemd/system-generators/systemd-gpt-auto-generator",
    "usr/lib/systemd/system-generators/systemd-ssh-generator", "usr/lib/systemd/system-generators/systemd-getty-generator",
    "usr/lib/systemd/system-generators/systemd-clonesetup-generator", "upstream-units.json", "etc/profile.d", "etc/ssh", "etc/X11",
    "etc/credstore", "etc/credstore.encrypted"};
const std::vector<std::pair<std::string, int>> groups = {
    {"adm", 4}, {"tty", 5}, {"disk", 6}, {"lp", 7}, {"kmem", 9}, {"cdrom", 11}, {"dialout", 18}, {"tape", 26}, {"clock", 33},
    {"kvm", 36}, {"utmp", 43}, {"sgx", 106}, {"users", 107}, {"empower", 108}, {"systemd-journal", 109}};
// What is left of the init system before systemd
const Words openrc_files = {
    "init", "etc/init.d", "etc/runlevels", "etc/conf.d", "etc/rc.conf", "lib/rc", "sbin/openrc", "sbin/openrc-init", "sbin/openrc-run",
    "sbin/openrc-shutdown", "sbin/rc-service", "sbin/rc-sstat", "sbin/rc-update", "sbin/start-stop-daemon", "sbin/supervise-daemon",
    "bin/rc-status", "usr/bin/rc-status", "etc/dbus-1/openwave-openrc-session.conf", "etc/openwave/openrc-default-services", "etc/local.d"};

const Words required_units = {
    "dbus.socket", "systemd-journald.service", "systemd-logind.service", "systemd-udevd.service", "openwave-selinux-enforcing.service",
    "openwave-identityd.socket", "com.openwave.appd.service", "com.openwave.permissiond.service", "powerd.service", "connectivityd.service",
    "timed.service", "loggerd.service", "audiod.service", "camerad.service", "contactsd.service", "openwave-ocean.service",
    "NetworkManager.service"};
const Words required_user_units = {"com.openwave.promptd.service", "wallpaperagentd.service", "openwave-portal.service"};

bool is_left_out(const std::string &path)
{
    return std::any_of(left_out_beginnings.begin(), left_out_beginnings.end(), [&](const std::string &part) { return starts(path, part); })
        || std::any_of(left_out_endings.begin(), left_out_endings.end(), [&](const std::string &part) { return ends(path, part); })
        || std::any_of(left_out.begin(), left_out.end(), [&](const std::string &part) { return path == part || starts(path, part + "/"); });
}

void place(const Path &from, const Path &to)
{
    if (is_link(to) || is_file(to))
        remove_file(to);
    else if (is_folder(to))
        fail("refusing to replace directory " + to.string() + " with " + from.string());
    make_folders(to.parent_path());
    if (is_link(from))
        make_link(link_target(from), to);
    else
        copy_over(from, to);
}

size_t merge(const Path &from, const Path &tree)
{
    size_t count = 0;
    walk(from, false, [&](const Path &folder, Words &folders, Words &files) {
        const std::string path = path_below(folder, from);
        if (is_left_out(path)) {
            folders.clear();
            return;
        }
        const Path to = path == "." ? tree : tree / path;
        if (is_link(to))
            fail("refusing to write through symlinked directory " + to.string());
        make_folders(to);
        Words names = files;
        std::sort(names.begin(), names.end());
        std::copy_if(folders.begin(), folders.end(), std::back_inserter(names), [&](const std::string &name) { return is_link(folder / name); });
        for (const std::string &name : names) {
            if (is_left_out(path == "." ? name : path + "/" + name))
                continue;
            place(folder / name, to / name);
            ++count;
        }
    });
    return count;
}

size_t add_sysroot_libraries(const Path &sysroot, const Path &tree)
{
    const Path folder = sysroot / "usr/lib64";
    std::set<Path> files;
    for (const std::string &pattern : sysroot_libraries)
        for (const Path &path : files_like(folder, pattern))
            files.insert(path);
    for (const char *name : {"libseccomp.so.2", "libpam.so.0"})
        if (std::none_of(files.begin(), files.end(), [&](const Path &path) { return starts(path.filename().string(), name); }))
            fail(std::string(name) + " is missing from the target sysroot");
    for (const Path &path : files)
        place(path, tree / "usr/lib64" / path.filename());
    if (!is_folder(folder / "security"))
        fail("PAM modules are missing from the target sysroot");
    return files.size() + merge(folder / "security", tree / "usr/lib64/security");
}

void build_hardware_database(const Path &stage, const Path &tree)
{
    const Said said = ask({.words = {stage / "usr/bin/systemd-hwdb", "--root", tree, "--usr", "update"},
                           .with = {{"LD_LIBRARY_PATH", stage / "usr/lib64/systemd"}}});
    if (said.code)
        fail("systemd-hwdb failed: " + strip(said.errors.empty() ? said.output : said.errors));
    if (!is_file(tree / "usr/lib/udev/hwdb.bin"))
        fail("systemd-hwdb produced no usr/lib/udev/hwdb.bin");
}

void add_groups(const Path &tree)
{
    const Path file = tree / "etc/group";
    if (is_link(file) || !is_file(file))
        fail("rootfs/etc/group must be a regular file");
    Words all = lines(read(file)), names, numbers;
    for (const std::string &line : all) {
        const Words parts = split(line, ':');
        names.push_back(parts[0]);
        if (parts.size() >= 4)
            numbers.push_back(parts[2]);
    }
    for (const auto &[name, number] : groups) {
        if (one_of(name, names))
            continue;
        if (one_of(std::to_string(number), numbers))
            fail("group id " + std::to_string(number) + " for " + name + " is already used");
        all.push_back(name + ":x:" + std::to_string(number) + ":");
    }
    write(file, join(all, "\n") + "\n");
}

void link_init(const Path &tree)
{
    if (is_link(tree / "sbin") || !is_folder(tree / "sbin"))
        fail("rootfs/sbin must be a real directory");
    remove_file(tree / "sbin/init");
    make_link("../usr/lib/systemd/systemd", tree / "sbin/init");
    remove_file(tree / "init");
    make_link("sbin/init", tree / "init");
}

size_t add_dbus(const Path &stage, const Path &tree)
{
    for (const std::string &file : dbus_files) {
        if (!is_file(stage / file) && !is_link(stage / file))
            fail("dbus stage lacks " + file + "; build //:system_stage with ./build-openwave");
        place(stage / file, tree / file);
    }
    return dbus_files.size();
}

size_t remove_openrc(const Path &tree)
{
    size_t count = 0;
    for (const std::string &file : openrc_files)
        if (present(tree / file)) {
            remove_tree(tree / file);
            ++count;
        }
    return count;
}

// The names between two @ that nothing was put in for
Words leftovers(const std::string &text)
{
    Words found;
    for (size_t at = 0; (at = text.find('@', at)) != text.npos; ++at) {
        const size_t end = text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_", at + 1);
        if (end != text.npos && end > at + 1 && text[end] == '@') {
            found.push_back(text.substr(at, end + 1 - at));
            at = end;
        }
    }
    return found;
}

// Units of other projects, made from their own templates. upstream-units.json says what to fill in and what to change.
size_t add_upstream_units(const Path &list, const Path &tree)
{
    struct Link {
        Path folder;
        std::string unit;
    };
    std::vector<Link> wanted;
    const Json entries = Json::parse(read(list));
    for (const Json &entry : entries.items) {
        const Path source = root() / entry.word("source");
        const std::string name = source.extension() == ".in" ? source.stem() : source.filename();
        std::string text = read(source);
        if (const Json *values = entry.find("vars"))
            for (const auto &[key, value] : values->members)
                text = replace(text, "@" + key + "@", value.text);
        if (const Json *changes = entry.find("replace"))
            for (const auto &[before, after] : changes->members) {
                if (!has(text, before))
                    fail(source.string() + ": expected text not found: " + before);
                text = replace(text, before, after.text);
            }
        if (const Words names = leftovers(text); !names.empty())
            fail(source.string() + ": unresolved substitutions " + join(names, " "));
        const Path folder = tree / "usr/lib/systemd" / entry.word("scope", "system");
        make_folders(folder);
        write(folder / name, text);
        set_mode(folder / name, 0644);
        for (const std::string &target : entry.words("wanted_by"))
            wanted.push_back({folder / (target + ".wants"), name});
        for (const std::string &line : lines(text)) {
            const auto [key, value] = cut(line, "=");
            for (const std::string &word : fields(value)) {
                if (key == "WantedBy" || key == "RequiredBy") {
                    wanted.push_back({folder / (word + (key == "WantedBy" ? ".wants" : ".requires")), name});
                } else if (key == "Alias") {
                    remove_file(folder / word);
                    make_link(name, folder / word);
                }
            }
        }
    }
    for (const Link &link : wanted) {
        make_folders(link.folder);
        remove_file(link.folder / link.unit);
        make_link("../" + link.unit, link.folder / link.unit);
    }
    return entries.items.size();
}

// Like guest_path, but a path that leads nowhere is no mistake here: it is what is being checked.
std::optional<Path> follow(const Path &tree, const std::string &path)
{
    const Words first = split(path, '/');
    std::deque<std::string> pending(first.begin(), first.end());
    Path current = tree;
    for (int links = 0; !pending.empty();) {
        const std::string part = pending.front();
        pending.pop_front();
        if (part.empty() || part == ".")
            continue;
        if (part == "..") {
            current = current == tree ? tree : current.parent_path();
            continue;
        }
        if (!is_link(current / part)) {
            current /= part;
            continue;
        }
        if (++links > 40)
            return {};
        const std::string to = link_target(current / part);
        if (starts(to, "/"))
            current = tree;
        const Words more = split(to, '/');
        pending.insert(pending.begin(), more.begin(), more.end());
    }
    return current;
}

// The services that this tree has the source of
std::set<std::string> own_units()
{
    std::set<std::string> names;
    for (const Path &path : everything_in(root() / "userspace"))
        if (path.extension() == ".service")
            names.insert(path.filename());
    if (is_folder(root() / "OceanLauncher"))
        for (const std::string &app : names_in(root() / "OceanLauncher"))
            for (const Path &path : files_like(root() / "OceanLauncher" / app, "*.service"))
                names.insert(path.filename());
    return names;
}

} // namespace

size_t stage_services(const Path &services, const Path &tree)
{
    size_t count = 0;
    const auto put = [&](const std::vector<Path> &files) {
        for (const Path &path : files)
            place(path, tree / path_below(path, services));
        count += files.size();
    };
    put(files_like(services / "usr/libexec", "openwave-android-*"));
    if (!is_folder(services / "System/Services"))
        fail("daemons stage lacks System/Services; run make -C userspace/daemons install");
    put(files_like(services / "System/Services", "*"));
    for (const char *scope : {"system", "user"}) {
        std::vector<Path> files = everything_in(services / "usr/lib/systemd" / scope);
        std::erase_if(files, [](const Path &path) { return !is_file(path) && !is_link(path); });
        std::sort(files.begin(), files.end());
        put(files);
    }
    put(files_like(services / "usr/share/dbus-1/system.d", "org.openwave.*"));
    put(files_like(services / "usr/share/dbus-1/services", "org.openwave.*"));
    put(files_like(services / "usr/lib/tmpfiles.d", "openwave-*.conf"));
    // The root folder of diagshell@.service, with the empty folders that it mounts others on
    const char *const shell = "usr/share/openwave/diagshell";
    if (is_folder(services / shell))
        count += merge(services / shell, tree / shell);
    return count;
}

Stages usual_stages()
{
    const Path built = root() / "out/sdk-dependencies" / default_target / "systemd-openwave";
    return {built / "stage", root() / "toolchain/sysroot" / default_target, root() / "userspace/systemd", built / "dbus-stage", {}, {}};
}

void stage_systemd(const Path &tree, const Stages &stages)
{
    if (is_link(tree) || !is_folder(tree))
        fail("rootfs must be a real directory: " + tree.string());
    if (real(tree) == real(root() / "rootfs"))
        fail("refusing to modify the repository rootfs; stage onto a copy");
    if (!is_file(stages.systemd / "usr/lib/systemd/systemd"))
        fail("no systemd binary in " + stages.systemd.string() + "; build //:system_stage with ./build-openwave");
    size_t count = merge(stages.systemd, tree);
    count += add_sysroot_libraries(stages.sysroot, tree);
    if (is_folder(stages.units))
        count += merge(stages.units, tree);
    count += add_dbus(stages.dbus, tree);
    if (!stages.services.empty())
        count += stage_services(stages.services, tree);
    if (!stages.packages.empty())
        install_packages(tree, stages.packages);
    place(root() / "config/network/NetworkManager.conf", tree / "etc/NetworkManager/NetworkManager.conf");
    place(root() / "userspace/waydroid/systemd/waydroid.tmpfiles.conf", tree / "usr/lib/tmpfiles.d/waydroid.conf");
    count += 2;
    if (is_file(stages.units / "upstream-units.json"))
        count += add_upstream_units(stages.units / "upstream-units.json", tree);
    add_groups(tree);
    build_hardware_database(stages.systemd, tree);
    count += remove_openrc(tree);
    link_init(tree);
    say("staged " + std::to_string(count) + " entries into " + tree.string());
}

Words problems_of(const Path &tree)
{
    Words problems;
    if (!is_link(tree / "sbin/init") || link_target(tree / "sbin/init") != "../usr/lib/systemd/systemd")
        problems.push_back("/sbin/init is not the systemd link");
    else if (!is_file(tree / "usr/lib/systemd/systemd"))
        problems.push_back("/usr/lib/systemd/systemd is missing");
    for (const std::string &file : openrc_files)
        if (file != "init" && present(tree / file))
            problems.push_back("OpenRC leftover: /" + file);
    if (fs::exists(tree / "init") && !(is_link(tree / "init") && link_target(tree / "init") == "sbin/init"))
        problems.push_back("/init is not the compatibility link to /sbin/init");
    const Path system = tree / "usr/lib/systemd/system", user = tree / "usr/lib/systemd/user";
    for (const std::string &name : required_units)
        if (!fs::exists(system / name))
            problems.push_back("missing system unit " + name);
    for (const std::string &name : required_user_units)
        if (!fs::exists(user / name))
            problems.push_back("missing user unit " + name);
    for (const Path &scope : {system, user})
        for (const Path &link : everything_in(scope)) {
            const std::string folder = link.parent_path().extension();
            if (is_link(link) && (folder == ".wants" || folder == ".requires") && link_target(link) != "/dev/null" && !fs::exists(link))
                problems.push_back("dangling unit link " + path_below(link, tree));
        }
    if (!is_file(system / "sysinit.target.d/10-openwave-security.conf"))
        problems.push_back("sysinit.target is not wired to the SELinux enforcing check");
    const std::set<std::string> own = own_units();
    for (const Path &scope : {system, user})
        for (const Path &unit : files_like(scope, "*.service")) {
            const std::string name = unit.filename();
            if (!own.count(name))
                continue;
            const std::string text = read(unit);
            if (has(text, "rc-service") || has(text, "rc-update") || has(text, "openrc") || has(text, "/etc/init.d"))
                problems.push_back(name + " still refers to OpenRC");
            std::optional<Path> service_root = tree;
            for (const std::string &line : lines(text))
                if (starts(line, "RootDirectory=/") && fields(line).size() == 1)
                    service_root = follow(tree, cut(line, "=").second);
            for (const std::string &line : lines(text)) {
                const auto [key, value] = cut(line, "=");
                if (!one_of(key, {"ExecStart", "ExecStartPre", "ExecStartPost", "ExecStop", "ExecStopPost", "ExecReload"}))
                    continue;
                const std::string command = strip(value), path = command.substr(std::min(command.find_first_not_of("-@+!:"), command.size()));
                if (!starts(path, "/") || starts(path, "/Applications/"))
                    continue;
                const std::string program = fields(path)[0];
                const auto file = service_root ? follow(*service_root, program) : std::nullopt;
                if (!file || !fs::exists(*file))
                    problems.push_back(name + ": missing executable " + program);
            }
        }
    return problems;
}

int stage_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool stage-systemd --rootfs FOLDER [--stage FOLDER] [--sysroot FOLDER] [--units FOLDER]\n"
                           "           [--dbus-stage FOLDER] [--daemons-stage FOLDER] [--rpms FOLDER]\n"
                           "Adds systemd, D-Bus and OpenWave's services to a COPY of the runtime tree.");
    Stages stages = usual_stages();
    const Path tree = options.needed("--rootfs");
    stages.systemd = options.value("--stage", stages.systemd);
    stages.sysroot = options.value("--sysroot", stages.sysroot);
    stages.units = options.value("--units", stages.units);
    stages.dbus = options.value("--dbus-stage", stages.dbus);
    stages.services = options.value("--daemons-stage");
    stages.packages = options.value("--rpms");
    options.rest(0, 0);
    stage_systemd(tree, stages);
    return 0;
}

int validate_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool validate-rootfs FOLDER\nChecks a tree that is ready to start, without changing it.");
    const Words problems = problems_of(existing(options.rest(1, 1)[0]));
    for (const std::string &problem : problems)
        std::fprintf(stderr, "FAIL %s\n", problem.c_str());
    say("systemd rootfs validation: " + std::to_string(problems.size()) + " problem(s)");
    return problems.empty() ? 0 : 1;
}
