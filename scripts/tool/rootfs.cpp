#include "../../cmake/bundle-manifest.h"
#include "rootfs.h"

#include "engine.h"
#include "entries.h"
#include "selinux.h"

#include <algorithm>
#include <cstdio>
#include <set>

namespace {

const std::set<std::string, std::less<>> programs = {
    "busybox", "sh", "env", "ip", "mount", "umount", "dbus-daemon", "udevadm", "pipewire", "wireplumber", "wpctl", "nm-online", "getent",
    "iconv", "locale", "gsettings", "gio", "gdbus", "bwrap", "python3", "python3.14"};
const std::set<std::string, std::less<>> system_programs = {
    "NetworkManager", "avahi-daemon", "iconvconfig", "iptables-apply", "xtables-legacy-multi", "iptables", "iptables-legacy",
    "iptables-restore", "iptables-legacy-restore", "iptables-save", "iptables-legacy-save", "ip6tables", "ip6tables-legacy",
    "ip6tables-restore", "ip6tables-legacy-restore", "ip6tables-save", "ip6tables-legacy-save"};
const std::set<std::string, std::less<>> shared_data = {
    "X11", "alsa", "alsa-card-profile", "applications", "avahi", "dbus-1", "desktop-directories", "icons", "metainfo", "drirc.d",
    "fontconfig", "fonts", "glib-2.0", "libdrm", "licenses", "locale", "ocean-browser", "openwave-android", "pipewire", "pixmaps",
    "spa-0.2", "wireplumber", "xkeyboard-config-2", "xml", "zoneinfo", "xdg-desktop-portal"};
const std::set<std::string, std::less<>> qml_modules = {
    "OpenWave/Application", "OpenWave/Cover", "OpenWave/Overlay", "OpenWave/Fonts", "OpenWave/Theme", "OpenWave/Contacts", "OpenWave/Controls",
    "QML", "QtQml", "QtQml/Models", "QtQml/WorkerScript", "QtQuick", "QtQuick/Window", "QtQuick/Controls", "QtQuick/Controls/impl",
    "QtQuick/Controls/Basic", "QtQuick/Controls/Basic/impl", "QtQuick/Controls/Fusion", "QtQuick/Controls/Fusion/impl",
    "QtQuick/Templates", "QtQuick/Effects", "QtQuick/Layouts", "QtQuick/Shapes", "QtQuick/Dialogs", "QtQuick/Dialogs/quickimpl",
    "Qt/labs/folderlistmodel", "QtWayland/Compositor", "QtWayland/Compositor/XdgShell"};
const std::set<std::string, std::less<>> qt_plugins = {
    "platforms/libqeglfs.so", "platforms/libqwayland.so", "platforms/libhwcomposer.so",
    "egldeviceintegrations/libqeglfs-kms-integration.so", "wayland-shell-integration/libxdg-shell.so",
    "wayland-graphics-integration-client/libqt-plugin-wayland-egl.so",
    "wayland-graphics-integration-server/libqt-wayland-compositor-wayland-egl.so",
    "wayland-graphics-integration-server/libqt-wayland-compositor-linux-dmabuf-unstable-v1.so",
    "platforminputcontexts/libcomposeplatforminputcontextplugin.so", "sqldrivers/libqsqlite.so", "contacts/libqtcontacts_sqlite.so",
    "iconengines/libqsvgicon.so", "tls/libqopensslbackend.so"};
// Folders in usr/lib and usr/lib64 that are only for developing, or that belong to the browser engine
const Words library_folders_left_out = {"include", "cmake", "pkgconfig", "objects-Release", "metatypes", "mkspecs", "modules", "sbom",
                                        "glib-2.0", "icu", "libpng", "audit", "gobject-introspection", "gstreamer-1.0", "wpe-webkit-2.0", "gio"};
const Words development_files = {".a", ".o", ".la", ".prl", ".pc", ".cmake", ".h", ".hpp", ".qmltypes"};
const char *const engine_app = "com.openwave.ocean";

const Words former_programs = {"ocean-launcher", "ocean-browser", "ocean-files", "ocean-settings", "openwave-shell"};
const Words services = {"openwave-portal", "wallpaperagentd", "timed", "connectivityd", "audiod", "camerad", "contactsd",
                        "xdg-desktop-portal-openwave"};
const std::map<std::string, std::string> system_apps = {
    {"com.openwave.shell", "ocean-launcher"}, {"com.openwave.ocean", "ocean"}, {"com.openwave.files", "ocean-files"},
    {"com.openwave.settings", "ocean-settings"}, {"com.openwave.photos", "ocean-photos"}, {"com.openwave.unarchiver", "ocean-unarchiver"},
    {"com.openwave.calculator", "ocean-calculator"}, {"com.openwave.notes", "ocean-notes"}, {"com.openwave.phone", "ocean-phone"},
    {"com.openwave.camera", "ocean-camera"}, {"com.openwave.contacts", "ocean-contacts"}};

// Android support is a package of its own
const Words android_folders = {"usr/lib/waydroid", "usr/libexec/lxc", "usr/lib64/lxc", "usr/share/lxc", "usr/share/waydroid-extra",
                               "usr/libexec/openwave-waydroid", "usr/share/openwave-waydroid"};
const std::set<std::string, std::less<>> android_files = {
    "usr/bin/waydroid", "usr/sbin/init.lxc", "usr/sbin/init.lxc.static", "usr/sbin/dnsmasq", "usr/libexec/openwave-waydroid-binder.py",
    "usr/libexec/openwave-waydroid-windows.py", "usr/libexec/openwave-waydroid-first-run.py", "usr/libexec/openwave-waydroid-share.py",
    "usr/libexec/openwave-waydroid-home.py", "System/Services/waydroidd", "System/Services/waydroidd-launcher",
    "System/Services/waydroid-privd", "System/Tests/waydroid-manager-qa", "etc/local.d/zy-openwave-android.start",
    "usr/share/applications/Waydroid.desktop", "usr/share/applications/waydroid.app.install.desktop",
    "usr/share/applications/waydroid.market.desktop", "usr/share/desktop-directories/waydroid.directory",
    "usr/share/metainfo/id.waydro.waydroid.metainfo.xml", "usr/share/icons/hicolor/512x512/apps/waydroid.png",
    "etc/xdg/menus/applications-merged/waydroid.menu", "usr/share/polkit-1/actions/id.waydro.Container.policy",
    "usr/share/dbus-1/system.d/org.openwave.WaydroidPrivd.conf", "usr/share/dbus-1/system-services/org.openwave.WaydroidPrivd.service",
    "usr/share/dbus-1/system-services/id.waydro.Container.service"};

bool inside(std::string_view path, std::string_view folder)
{
    return path == folder || (starts(path, folder) && path[folder.size()] == '/');
}

std::string parent_of(const std::string &path)
{
    const size_t end = path.rfind('/');
    return end == path.npos ? std::string() : path.substr(0, end);
}

bool android_path(const std::string &path, const Words &parts)
{
    if (android_files.count(path)
        || std::any_of(android_folders.begin(), android_folders.end(), [&](const std::string &folder) { return inside(path, folder); }))
        return true;
    if (parts.size() == 3 && starts(path, "usr/bin/lxc-"))
        return true;
    for (const char *library : {"liblxc.so", "libgbinder.so", "libglibutil.so", "libseccomp.so"})
        if (parts.size() == 3 && starts(path, std::string("usr/lib64/") + library))
            return true;
    return starts(path, "usr/lib64/python3.14/site-packages/gbinder");
}

bool qml_path(const Words &parts, const Path &sysroot)
{
    const auto folder = [&](size_t count) { return join(Words(parts.begin() + 2, parts.begin() + long(count)), "/"); };
    if (qml_modules.count(folder(parts.size() - 1)))
        return true;
    for (size_t count = parts.size() - 1; count > 2; --count)
        if (fs::exists(sysroot / "usr/qml" / folder(count) / "qmldir"))
            return qml_modules.count(folder(count));
    return false;
}

// Keeps the links of BusyBox's programs when /bin is part of /usr/bin
bool busybox_link(const Path &source, const std::string &path)
{
    const std::string folder = parent_of(path);
    if ((folder != "usr/bin" && folder != "usr/sbin") || !is_link(source))
        return false;
    const Path to = (Path("/" + folder) / link_target(source)).lexically_normal();
    return to == "/bin/busybox" || to == "/usr/bin/busybox";
}

void copy_into_tree(const Path &from, const Path &to, const Path &sdk)
{
    make_folders(to.parent_path());
    if (is_folder(to) && !is_link(to))
        remove_tree(to);
    else
        remove_file(to);
    if (!is_link(from)) {
        copy_over(from, to);
        return;
    }
    const std::string target = link_target(from);
    // A link out of its own folder would point into the SDK, so the file itself is copied.
    if (!is_folder(from) && !starts(target, "/") && has(target, "/") && below(real(from.parent_path() / target), real(sdk)))
        copy_over(from.parent_path() / target, to);
    else
        make_link(target, to);
}

// Files and links below TOP. Links to folders outside it are followed.
std::vector<Path> files_of(const Path &top)
{
    std::vector<Path> found;
    const Path all = real(top);
    walk(top, true, [&](const Path &folder, Words &folders, Words &files) {
        if (inside(path_below(folder, top), "usr"))
            std::erase_if(folders, [](const std::string &name) { return name == ".git" || name == "__MACOSX"; });
        for (const std::string &name : files)
            found.push_back(folder / name);
        std::erase_if(folders, [&](const std::string &name) {
            const Path path = folder / name;
            const bool stays = is_link(path) && (starts(link_target(path), "/") || below(real(path), all));
            if (stays)
                found.push_back(path);
            return stays;
        });
    });
    return found;
}

bool is_app_id(const std::string &id)
{
    const Words parts = split(id, '.');
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].empty() || !isalnum(static_cast<unsigned char>(parts[i][0])) || (i == 0 && !isalpha(static_cast<unsigned char>(parts[i][0])))
            || !std::all_of(parts[i].begin(), parts[i].end(),
                            [](char c) { return c == '_' || c == '-' || isalnum(static_cast<unsigned char>(c)); }))
            return false;
    return parts.size() >= 3;
}

// An installed app against its declaration, and its entry in the list of apps
void check_bundle(const Path &tree, const Path &bundle, bool system)
{
    if (!is_folder(bundle) || is_link(bundle))
        fail("Invalid installed bundle directory: " + bundle.string());
    const std::string id = bundle.filename();
    const std::string text = read(bundle / "manifest.json");
    if (text.size() > 65536)
        fail("Oversized manifest: " + (bundle / "manifest.json").string());
    const Json manifest = Json::parse(text);
    const Json *schema = manifest.find("schemaVersion");
    if (manifest.word("id") != id || !schema || !(*schema == Json(1)) || !is_app_id(id))
        fail("Installed app has a wrong ID or manifest version: " + id);
    const std::string program = manifest.word("executable");
    const Words parts = split(program, '/');
    if (!starts(program, "bin/") || one_of("", parts) || one_of(".", parts) || one_of("..", parts) || !is_file(bundle / program))
        fail("Invalid bundle executable: " + id);
    if (const auto app = system_apps.find(id); app != system_apps.end() && program != "bin/" + app->second)
        fail("System app has the wrong executable name: " + id);
    if (!is_file(bundle / "Application.toml"))
        fail("Bundle has no Application.toml: " + id);

    Bundle wanted;
    try {
        wanted = make_bundle(read(bundle / "Application.toml"), system);
    } catch (const std::runtime_error &problem) {
        fail("Application.toml of " + id + ": " + problem.what());
    }
    if (!(Json::parse(wanted.manifest) == manifest))
        fail("manifest.json of " + id + " does not match its Application.toml\n--- generated\n" + wanted.manifest + "\n--- installed\n"
             + manifest.dump());
    const std::string name = id + ".desktop";
    const Path entry = bundle / "share/applications" / name;
    if (!wanted.desktop_entry.empty() && (!is_file(entry) || read(entry) != wanted.desktop_entry))
        fail("The desktop entry of " + id + " is missing or does not match its Application.toml");
    if (system && is_file(entry)) {
        const Path link = tree / "usr/share/applications" / name;
        remove_file(link);
        make_link(path_below(entry, link.parent_path()), link);
    }

    for (const char *folder : {"bin", "sbin", "lib", "lib64", "plugins", "qml", "resources", "resources/images", "resources/sounds",
                               "resources/fonts", "share", "share/icons", "share/translations", "share/data"})
        make_folders(bundle / folder);
    walk(bundle, false, [](const Path &folder, Words &folders, Words &files) {
        set_mode(folder, 0755);
        for (const Words *names : {&folders, &files})
            for (const std::string &name : *names) {
                const Path path = folder / name;
                if (is_link(path))
                    fail("Symlinks are not accepted in installed bundles: " + path.string());
                if (is_file(path))
                    set_mode(path, may_run(path) ? 0755 : 0644);
            }
    });
}

// Copies folders with their modes, apart from those below usr: these come with their files
void take_over_modes(const Path &from, const Path &to, bool make)
{
    walk(from, false, [&](const Path &folder, Words &, Words &) {
        const Path path = path_below(folder, from), copy = path == "." ? to : to / path;
        if (make && path != "." && !inside(path.string(), "usr"))
            make_folders(copy);
        if ((!make || !inside(path.string(), "usr")) && is_folder(copy) && !(make && path == "."))
            set_mode(copy, mode_of(folder));
    });
}

} // namespace

bool runtime_path(const std::string &path, const Path &sysroot)
{
    const Words parts = split(path, '/');
    const std::string &top = parts[0], &name = parts.back(), extension = Path(name).extension();
    if (android_path(path, parts) || former_entry(path))
        return false;
    if (parts.size() >= 3 && starts(path, "usr/bin/") && one_of(parts[2], former_programs))
        return false;
    if (parts.size() >= 3 && starts(path, "usr/libexec/") && one_of(parts[2], services))
        return false;
    if (inside(path, "usr/share/ocean-browser"))
        return false;
    const bool for_development = one_of(extension, development_files) || one_of(".git", parts);
    if ((top == "System" || top == "Applications") && for_development)
        return false;
    if (path == "usr/lib/fonts/SourceSansPro-ExtraLight.otf" || path == "usr/lib64/fonts/SourceSansPro-ExtraLight.otf")
        return false;
    if (top != "usr")
        return true;
    if (for_development || one_of("__MACOSX", parts) || name == ".DS_Store" || parts.size() < 3)
        return false;
    const std::string &kind = parts[1], &what = parts[2];
    if (kind == "bin")
        return programs.count(what);
    if (kind == "sbin")
        return system_programs.count(what);
    if (kind == "libexec")
        return !starts(what, "qt-") && !starts(what, "qt_") && !starts(what, "nm-initrd-") && what != "gstreamer-1.0";
    if (kind == "share")
        return shared_data.count(what);
    if (kind == "plugins")
        return qt_plugins.count(path.substr(12)) || what == "imageformats" || (what == "generic" && starts(name, "libqevdev"));
    if (kind == "qml")
        return qml_path(parts, sysroot);
    if (kind == "lib" || kind == "lib64") {
        if (one_of(what, library_folders_left_out) || starts(path, "usr/" + kind + "/qt6/qml/org/"))
            return false;
        return parts.size() > 3 || what == "fonts"; // the libraries themselves come with the programs that need them
    }
    return false;
}

bool allowed_from(Origin origin, const std::string &path)
{
    if (inside(path, "usr/libexec/wpe-webkit-2.0") && origin != Origin::stage)
        return false;
    return origin == Origin::base || (!inside(path, "etc/selinux") && !inside(path, "etc/runlevels"));
}

bool foreign_program(const Path &path, const std::string &target)
{
    return is_elf(path) && elf_machine(path) != machine_of(target);
}

Words private_libraries(const std::string &path)
{
    const Words parts = split(path, '/');
    if (parts[0] == "System" || parts[0] == "Applications") {
        const size_t count = std::min<size_t>(parts.size(), parts[0] == "System" ? 3 : 2);
        const std::string bundle = join(Words(parts.begin(), parts.begin() + long(count)), "/");
        return {bundle + "/lib", bundle + "/lib64"};
    }
    if (inside(path, "usr/lib64/hybris") || path == "usr/plugins/platforms/libhwcomposer.so")
        return {"usr/lib64/hybris"};
    return {};
}

// Folders where the shell's service mounts Android's. The system image is read-only, so they must be in it.
Words container_mount_points(const Path &tree)
{
    Words names;
    if (is_file(tree / container_settings))
        for (const std::string &line : lines(read(tree / container_settings)))
            if (starts(line, "BindPaths=") || starts(line, "BindReadOnlyPaths="))
                names.push_back(line.substr(line.rfind(":/") + 2));
    return names;
}

Words needed_libraries(const Path &program, const std::string &target, const Path &sdk, const Path &tree, Json &changed_runpaths)
{
    if (elf_machine(program) != machine_of(target))
        fail("Wrong ELF architecture in " + program.string() + "; expected " + target);
    Elf elf = read_elf(program);
    if (!elf.loader.empty())
        elf.needed.push_back(Path(elf.loader).filename());
    for (const std::string &runpath : elf.runpaths) {
        Words valid = split(runpath, ':');
        std::erase_if(valid, [](const std::string &entry) {
            for (const char *known : {"$ORIGIN", "/usr/", "/lib", "/System/Applications/", "/Applications/"})
                if (starts(entry, known))
                    return false;
            return true;
        });
        const std::string fixed = join(valid, ":");
        if (fixed == runpath)
            continue;
        const auto patchelf = is_file(sdk / "bin/patchelf") ? std::optional(sdk / "bin/patchelf") : find_program("patchelf");
        if (!patchelf)
            fail("Install host patchelf to remove development RPATH in " + program.string() + ": " + runpath);
        run({.words = {*patchelf, "--set-rpath", fixed, program}});
        changed_runpaths.items.push_back(Json::object({{"file", path_below(program, tree)}, {"before", runpath}, {"after", fixed}}));
    }
    return elf.needed;
}

void Resources::set(const std::string &path, const Path &source)
{
    if (const auto [place, added] = places.emplace(path, items.size()); added)
        items.emplace_back(path, source);
    else
        items[place->second].second = source;
}

void Resources::keep(const std::function<bool(const std::string &)> &wanted)
{
    std::erase_if(items, [&](const auto &item) { return !wanted(item.first); });
    places.clear();
    for (size_t i = 0; i < items.size(); ++i)
        places[items[i].first] = i;
}

void follow_folder_links(Resources &resources, const Words &links)
{
    Resources moved;
    for (const std::string &link : links) {
        const Path to = (Path("/" + parent_of(link)) / link_target(resources.at(link))).lexically_normal();
        const std::string folder = strip(to.string(), "/");
        for (const auto &[path, source] : resources.items)
            if (path != link && inside(path, link) && !resources.has(folder + path.substr(link.size())))
                moved.set(folder + path.substr(link.size()), source);
    }
    for (const auto &[path, source] : moved.items)
        resources.set(path, source);
}

void normalize_python(const Path &tree)
{
    const Path program = guest_path(tree, "/usr/bin/python3.14");
    if (!is_elf(program) || !(mode_of(program) & 0111))
        fail("OpenWave needs the target Python 3.14 executable");
    if (!is_file(guest_path(tree, "/usr/lib/python3.14/encodings/__init__.py"))
        && !is_file(guest_path(tree, "/usr/lib64/python3.14/encodings/__init__.py")))
        fail("OpenWave needs the Python 3.14 standard library");
    const Path folder = guest_path(tree, "/usr/bin"), launcher = folder / "python3";
    if (fs::exists(launcher) && !is_link(launcher))
        fail("Refusing to replace a separate Python interpreter");
    remove_file(launcher);
    make_link("python3.14", launcher);
    if (!is_file(guest_path(tree, "/usr/bin/env"))) {
        if (!is_elf(guest_path(tree, "/bin/busybox")))
            fail("OpenWave needs /usr/bin/env or the target BusyBox env applet");
        if (is_link(folder / "env"))
            remove_file(folder / "env");
        make_link("busybox", folder / "env");
    }
}

bool install_policy(const Path &tree, const Path &stage)
{
    if (!present(stage / policy_file()))
        return false;
    const Words files = {policy_file(), "etc/selinux/config", "etc/selinux/openwave/contexts/files/file_contexts",
                         "etc/selinux/openwave/build-manifest.json"};
    for (const std::string &file : files)
        if (is_link(stage / file) || !is_file(stage / file))
            fail("Staged SELinux artifact is missing or not a regular file: " + (stage / file).string());
    const Path folder = tree / "etc/selinux/openwave/policy";
    if (is_link(folder))
        fail("Symlink in trusted configuration path: " + folder.string());
    make_folders(folder);
    remove_old_policies(folder);
    for (const std::string &file : files) {
        make_folders((tree / file).parent_path());
        remove_file(tree / file);
        copy_over(stage / file, tree / file);
    }
    return true;
}

// appd trusts these files only with exactly these modes
void normalize_trusted_files(const Path &given)
{
    const Path tree = real(given);
    const auto fix = [&](const std::string &name, bool folder) {
        const Path path = tree / name;
        if (!present(path))
            fail("Missing trusted configuration path: " + path.string());
        if (is_link(path))
            fail("Symlink in trusted configuration path: " + path.string());
        if (folder ? !is_folder(path) : !is_file(path))
            fail(std::string("Expected ") + (folder ? "directory" : "regular file") + " in trusted configuration path: " + path.string());
        set_mode(path, folder ? 0755 : 0644);
    };
    for (const char *name : {"etc", "etc/openwave", "etc/dbus-1", "etc/selinux", "etc/selinux/openwave", "etc/selinux/openwave/policy",
                             "etc/selinux/openwave/contexts", "etc/selinux/openwave/contexts/files"})
        fix(name, true);
    for (const std::string &name : {std::string("etc/openwave/appd.conf"), std::string("etc/selinux/config"), policy_file(),
                                    std::string("etc/selinux/openwave/contexts/files/file_contexts")})
        fix(name, false);
    for (const Path &path : files_like(tree / "etc/dbus-1", "*.conf")) {
        if (is_link(path) || !is_file(path))
            fail("Invalid D-Bus configuration object: " + path.string());
        set_mode(path, 0644);
    }
}

namespace {

// Where a library comes from, and where it goes
struct Library {
    Path source;
    std::string path;
    int rank = -1;
};

class Assembler {
public:
    Assembler(const Assembly &settings, const Path &base, const Path &tree)
        : settings(settings), base(base), tree(tree), other_processor(machine_of(settings.target) != x86_64_machine)
    {
    }

    void work()
    {
        collect();
        copy();
        add_libraries();
        finish();
        for (const char *folder : {"System/Applications", "Applications"})
            for (const std::string &name : names_in(tree / folder))
                check_bundle(tree, tree / folder / name, folder[0] == 'S');
        const Path entries = tree / "usr/share/applications";
        write(entries / "mimeinfo.cache", mime_cache(entries));
        set_mode(entries / "mimeinfo.cache", 0644);
        check();
    }

private:
    std::vector<std::pair<Origin, Path>> sources() const
    {
        std::vector<std::pair<Origin, Path>> all = {{Origin::base, base}, {Origin::sysroot, settings.sysroot}, {Origin::stage, settings.stage}};
        std::erase_if(all, [](const auto &source) { return !fs::exists(source.second); });
        return all;
    }

    // Everything that could be needed, and what belongs on the phone
    void collect()
    {
        for (const auto &[origin, folder] : sources()) {
            take_over_modes(folder, tree, true);
            for (const Path &source : files_of(folder)) {
                const std::string path = path_below(source, folder), in = parent_of(path), name = source.filename();
                if (origin == Origin::base && other_processor && foreign_program(source, settings.target)) {
                    if (allowed_from(origin, path) && runtime_path(path, settings.sysroot))
                        foreign.insert(path);
                    continue;
                }
                if (has(name, ".so")) {
                    static const Words by_rank = {"usr/lib", "lib", "usr/lib64", "lib64"};
                    const auto place = std::find(by_rank.begin(), by_rank.end(), in);
                    if (place != by_rank.end()) {
                        const int rank = 4 * int(origin) + int(place - by_rank.begin());
                        if (Library &known = libraries[name]; rank > known.rank)
                            known = {source, path, rank};
                    } else if (!inside(path, "System") && !inside(path, "Applications") && !libraries.count(name)) {
                        libraries[name] = {source, path};
                    }
                }
                if (allowed_from(origin, path) && (runtime_path(path, settings.sysroot) || busybox_link(source, path)))
                    resources.set(path, source);
            }
        }
        Words links;
        for (const auto &[path, source] : resources.items)
            if (is_link(source) && is_folder(source))
                links.push_back(path);
        if (other_processor)
            follow_folder_links(resources, links);
        for (const std::string &path : foreign)
            if (!resources.has(path))
                missing.push_back(path);
        if (!missing.empty())
            say("Not available for " + settings.target + ", left out of the runtime: " + std::to_string(missing.size()) + " base files");
        resources.keep([&](const std::string &path) {
            return std::none_of(links.begin(), links.end(), [&](const std::string &link) { return path != link && inside(path, link); });
        });
        // An app whose program does not exist for this processor is left out as a whole.
        for (const auto &[id, program] : system_apps) {
            const std::string bundle = "System/Applications/" + id, entry = "usr/share/applications/" + id + ".desktop";
            if (!one_of(bundle + "/bin/" + program, missing))
                continue;
            unavailable.push_back(id);
            resources.keep([&](const std::string &path) { return !inside(path, bundle) && path != entry; });
            remove_tree(tree / bundle);
            say(id + " is not available for " + settings.target);
        }
    }

    void copy()
    {
        for (const auto &[path, source] : resources.items)
            copy_into_tree(source, tree / path, settings.sdk);
        engine = tree / "System/Applications" / engine_app;
        if (is_folder(engine)) {
            const auto found = find_program("patchelf");
            patchelf = found ? *found : settings.sdk / "bin/patchelf";
            const auto copied = add_engine(engine, engine_path, {settings.sysroot, base}, patchelf);
            say(std::string("Web engine deployed into ") + engine_app + ": " + std::to_string(copied.size()) + " files");
        }
        normalize_python(tree);
        for (const auto &source : sources())
            take_over_modes(source.second, tree, false);
    }

    void add_library(const std::string &name, std::vector<Path> &waiting)
    {
        const auto library = libraries.find(name);
        if (library == libraries.end())
            fail("Missing target runtime dependency: " + name);
        Path source = library->second.source, path = library->second.path;
        if (present(tree / path))
            return;
        copy_into_tree(source, tree / path, settings.sdk);
        for (int links = 0; is_link(tree / path); ++links) {
            if (links == 40)
                fail("Links that lead to each other: " + path.string());
            const std::string to = link_target(tree / path);
            const bool absolute = starts(to, "/");
            path = absolute ? Path(to).relative_path() : path.parent_path() / to;
            if (fs::exists(tree / path))
                break;
            source = absolute ? settings.sysroot / Path(to).relative_path() : source.parent_path() / to;
            copy_into_tree(source, tree / path, settings.sdk);
        }
        if (is_elf(tree / path))
            waiting.push_back(tree / path);
    }

    Words needed(const Path &program)
    {
        return needed_libraries(program, settings.target, settings.sdk, tree, runpaths);
    }

    bool in_engine(const Path &path) const
    {
        return std::any_of(engine_folders.begin(), engine_folders.end(), [&](const std::string &folder) { return below(path, engine / folder); });
    }

    // The libraries of every program, and the libraries that these need in turn
    void add_libraries()
    {
        for (const Path &path : files_like(settings.sysroot / "usr/lib64", "libopenwave-*.so*"))
            libraries[path.filename()] = {path, "usr/lib64/" + path.filename().string()};
        // Programs load these by name
        std::set<std::string> wanted = {"libnss_files.so.2", "libnss_dns.so.2", "libnss_compat.so.2", "libEGL.so.1", "libGLESv2.so.2", "libgbm.so.1"};
        const Path selinux = settings.sysroot / "usr/lib64/libselinux.so.1", sepol = settings.sysroot / "usr/lib64/libsepol.so.2";
        if (fs::exists(selinux) || fs::exists(sepol)) {
            if (!is_file(selinux) || !is_file(sepol))
                fail("Incomplete SELinux SDK: build libselinux and libsepol with ./build-openwave");
            wanted.insert({selinux.filename(), sepol.filename()});
        }
        const bool has_engine = is_folder(engine);
        std::vector<Path> waiting;
        for (const Path &path : files_of(tree))
            if (is_elf(path) && !(has_engine && in_engine(path)))
                waiting.push_back(path);
        while (!waiting.empty() || !wanted.empty()) {
            for (const std::string &name : wanted)
                add_library(name, waiting);
            wanted.clear();
            for (; !waiting.empty();) {
                const Path path = waiting.back();
                waiting.pop_back();
                if (!checked.insert(path.string()).second)
                    continue;
                const Words own = private_libraries(path_below(path, tree));
                for (const std::string &name : needed(path))
                    if (std::none_of(own.begin(), own.end(), [&](const std::string &folder) { return is_file(tree / folder / name); }))
                        wanted.insert(name);
            }
        }
        if (!has_engine)
            return;
        std::map<std::string, Path> known;
        for (const auto &[name, library] : libraries)
            known[name] = library.source;
        const auto copied = add_engine_libraries(engine, engine_path, known, {tree / "usr/lib64", tree / "usr/lib", tree / "lib64", tree / "lib"},
                                                 [&](const Path &path) { return needed(path); }, patchelf);
        size_t count = 0;
        for (const std::string &folder : engine_folders)
            for (const Path &path : everything_in(engine / folder))
                if (is_elf(path)) {
                    checked.insert(path.string());
                    ++count;
                }
        say(std::string("Web engine libraries private to ") + engine_app + ": " + std::to_string(copied.size()) + " copied, "
            + std::to_string(count) + " ELF files");
    }

    void finish()
    {
        Words folders = {"dev", "proc", "sys", "run", "tmp", "var", "Data", "System", "System/Applications", "System/Services", "Applications"};
        for (const std::string &name : container_mount_points(tree))
            folders.push_back(name);
        for (const std::string &name : folders)
            make_folders(tree / name);
        set_mode(tree / "tmp", 01777);
        set_mode(tree, 0755);
        install_policy(tree, settings.stage);
        normalize_trusted_files(tree);
        for (const char *name : {"usr", "usr/bin", "usr/libexec", "usr/share", "usr/share/applications", "usr/share/pixmaps", "var", "var/lib",
                                 "System", "System/Applications", "System/Services", "Applications"})
            set_mode(tree / name, 0755);
    }

    void check()
    {
        // The image step installs these later, from systemd, D-Bus and the appd package.
        Words later = {"init", "usr/bin/dbus-daemon", "System/Services/openwave-launch"};
        std::erase_if(later, [&](const std::string &name) { return !one_of(name, missing); });
        Words required = {"init", "System/Services/openwave-launch"};
        for (const auto &[id, program] : system_apps)
            if (!one_of(id, unavailable))
                required.push_back("System/Applications/" + id + "/bin/" + program);
        for (const std::string &name : services)
            required.push_back("System/Services/" + name);
        for (const std::string &name : required)
            if (!one_of(name, later) && !fs::exists(tree / name))
                fail("Missing runtime entry point: " + name);
        unsigned long size = 0;
        for (const Path &path : files_of(tree)) {
            if (inside(path_below(path, tree), "usr") && one_of(path.extension().string(), development_files))
                fail("Development file in rootfs: " + path.string());
            if (is_link(path) && (has(link_target(path), "toolchain") || has(link_target(path), "fakeroot")))
                fail("SDK link in runtime: " + path.string());
        }
        const Words aliases = library_aliases(tree, settings.target);
        const size_t count = verify_core_loader(tree, settings.target, later);
        const Json mesa = verify_mesa_runtime(tree, variable("OPENWAVE_MESA_RECORD", settings.sysroot / "usr/share/openwave/build/mesa.json"));
        if (is_link(tree / mesa_record))
            fail("Refusing symlinked graphics build record");
        write(tree / mesa_record, mesa.dump() + "\n");
        set_mode(tree / mesa_record, 0644);
        for (const Path &path : files_of(tree))
            if (!is_link(path))
                size += fs::file_size(path);
        const Json report = Json::object({{"graphics_verified", true},
                                          {"loader_aliases", aliases},
                                          {"loader_checked", count},
                                          {"target", settings.target},
                                          {"unavailable_base_files", missing},
                                          {"unavailable_bundles", unavailable},
                                          {"elf_files", checked.size()},
                                          {"bytes", size},
                                          {"rpath_fixes", runpaths},
                                          {"qml_modules", Words(qml_modules.begin(), qml_modules.end())},
                                          {"qt_plugins", Words(qt_plugins.begin(), qt_plugins.end())}});
        write(variable("OPENWAVE_ROOTFS_REPORT", root() / "out/rootfs-manifest.json"), report.dump() + "\n");
        char text[200];
        std::snprintf(text, sizeof text, ", %.1f MiB; %zu ELF files checked", double(size) / 1048576, checked.size());
        summary = text;
    }

    const Assembly &settings;
    const Path base, tree;
    const bool other_processor;
    const std::string engine_path = std::string("/System/Applications/") + engine_app;
    Resources resources;
    std::map<std::string, Library> libraries;
    std::set<std::string> foreign, checked;
    Words missing, unavailable;
    Path engine;
    std::string patchelf;
    Json runpaths = Json::list();

public:
    std::string summary;
};

} // namespace

void assemble(const Assembly &settings, const Path &base)
{
    const TemporaryFolder work(".rootfs-", settings.output.parent_path());
    Assembler assembler(settings, base, work.path);
    assembler.work();
    const std::string name = "rootfs-previous-" + random_name();
    const Path previous = settings.output.parent_path() / ("." + name);
    if (fs::exists(settings.output))
        fs::rename(settings.output, previous);
    fs::rename(work.path, settings.output);
    if (fs::exists(previous))
        move(previous, root() / "out" / name);
    say("Runtime tree: " + settings.output.string() + assembler.summary);
}

int assemble_command(const Words &words)
{
    Options options(words,
                    "Usage: openwave-tool assemble-rootfs [--base FOLDER]\n"
                    "       openwave-tool assemble-rootfs --normalize-trusted-metadata FOLDER\n"
                    "Puts the runtime tree together and checks every program's libraries before it replaces the last one.\n"
                    "The base is an earlier runtime tree. OPENWAVE_SDK, OPENWAVE_SYSROOT, OPENWAVE_RUNTIME_STAGE, OPENWAVE_ROOTFS,\n"
                    "OPENWAVE_ROOTFS_REPORT and OPENWAVE_MESA_RECORD name other places than the usual ones.");
    const Path sdk = variable("OPENWAVE_SDK", root() / "toolchain");
    const std::string triple = target();
    const Assembly settings = {triple, sdk, real(variable("OPENWAVE_SYSROOT", sdk / "sysroot" / triple)),
                               real(variable("OPENWAVE_RUNTIME_STAGE", root() / "out/staging" / triple / "userspace")),
                               real(variable("OPENWAVE_ROOTFS", root() / "rootfs"))};
    const std::string base = options.value("--base", settings.output), only = options.value("--normalize-trusted-metadata");
    options.rest(0, 0);
    if (!only.empty()) {
        normalize_trusted_files(only);
        say("Normalized trusted appd metadata in " + only);
        return 0;
    }
    if (!fs::exists(base))
        fail("There is no base tree: " + base);
    assemble(settings, existing(base));
    return 0;
}
