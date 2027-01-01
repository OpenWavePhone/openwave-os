#include "runtime.h"

#include "digest.h"

#include <algorithm>
#include <deque>
#include <set>

#include <unistd.h>

Path guest_path(const Path &tree, const std::string &path)
{
    const Words first = split(path, '/');
    std::deque<std::string> pending(first.begin(), first.end());
    Words parts;
    const auto here = [&] {
        Path whole = tree;
        for (const std::string &part : parts)
            whole /= part;
        return whole;
    };
    for (int links = 0; !pending.empty();) {
        const std::string part = pending.front();
        pending.pop_front();
        if (part.empty() || part == ".")
            continue;
        if (part == "..") {
            if (!parts.empty())
                parts.pop_back();
            continue;
        }
        const Path candidate = here() / part;
        if (!is_link(candidate)) {
            parts.push_back(part);
            continue;
        }
        if (++links > 40)
            fail("Guest symlink loop: " + path);
        const std::string to = link_target(candidate);
        if (starts(to, "/"))
            parts.clear();
        const Words more = split(to, '/');
        pending.insert(pending.begin(), more.begin(), more.end());
    }
    return here();
}

namespace {

const char *loader_of(const std::string &target)
{
    return machine_of(target) == x86_64_machine ? "/lib64/ld-linux-x86-64.so.2" : "/lib/ld-linux-aarch64.so.1";
}

std::string short_name(const std::string &target)
{
    return cut(target, "-").first;
}

void check_library_folder(const Path &tree, const std::string &folder)
{
    if (is_link(tree) || !is_folder(tree))
        fail("Invalid runtime root: " + tree.string());
    Path current = tree;
    for (const Path &part : Path(folder)) {
        current /= part;
        if (is_link(current) || (present(current) && !is_folder(current)))
            fail("Unsafe runtime library directory: " + current.string());
    }
}

} // namespace

Words library_aliases(const Path &given, const std::string &target)
{
    const int machine = machine_of(target);
    const Path tree = fs::absolute(given);
    for (const char *folder : {"lib", "lib64", "usr/lib", "usr/lib64"})
        check_library_folder(tree, folder);
    struct Library {
        std::string name;
        Path file;
        std::string sum;
    };
    std::vector<Library> libraries;
    for (const char *folder : {"lib", "usr/lib"}) {
        for (const Path &entry : files_like(tree / folder, "*.so*")) {
            const Path file = guest_path(tree, path_below(entry, tree));
            if (!is_file(file))
                fail("Broken runtime library: " + entry.string());
            if (!is_elf(file))
                continue; // a script for the linker
            if (elf_machine(file) != machine || elf_type(file) != shared_object)
                fail("Expected a " + short_name(target) + " shared library: " + entry.string());
            const std::string sum = sha256_of_file(file), name = entry.filename();
            const auto same = std::find_if(libraries.begin(), libraries.end(), [&](const Library &each) { return each.name == name; });
            if (same == libraries.end())
                libraries.push_back({name, file, sum});
            else if (same->sum != sum)
                fail("Conflicting runtime library: " + name);
            else
                same->file = file;
        }
    }
    std::vector<std::pair<Path, std::string>> additions;
    for (const Library &library : libraries) {
        for (const char *folder : {"lib64", "usr/lib64"}) {
            const Path known = tree / folder / library.name;
            if (!present(known))
                continue;
            const Path file = guest_path(tree, path_below(known, tree));
            if (!is_file(file) || sha256_of_file(file) != library.sum)
                fail("Conflicting loader default library: " + known.string());
        }
        const Path alias = tree / "usr/lib64" / library.name;
        if (!present(alias))
            additions.emplace_back(alias, path_below(library.file, alias.parent_path()));
    }
    // Everything was checked above, so the tree can be changed now.
    make_folders(tree / "usr/lib64");
    Words names;
    for (const auto &[alias, to] : additions) {
        make_link(to, alias);
        names.push_back(path_below(alias, tree));
    }
    return names;
}

Words guest_runner(const Path &given)
{
    const std::string tree = fs::absolute(given);
    if (const auto bwrap = find_program("bwrap"))
        return {*bwrap, "--ro-bind", tree, "/"};
    const auto chroot = find_program("chroot");
    if (variable("OPENWAVE_LOADER_USE_SUDO") == "1") {
        const auto sudo = find_program("sudo");
        if (!sudo || !chroot)
            fail("sudo and chroot are required for privileged loader verification");
        return {*sudo, "-n", *chroot, tree};
    }
    const auto unshare = find_program("unshare");
    if (!unshare || !chroot)
        fail("Loader verification requires host bwrap, unshare/chroot, or sudo/chroot");
    return {*unshare, "-Ur", *chroot, tree};
}

namespace {

// glibc says this about a library without versions. It works all the same.
bool only_a_warning(const std::string &line)
{
    return has(line, ": no version information available (required by ") && ends(line, ")");
}

Words loader_variables()
{
    Words names = {"GLIBC_TUNABLES"};
    for (char **entry = environ; *entry; ++entry)
        if (starts(*entry, "LD_"))
            names.push_back(cut(*entry, "=").first);
    return names;
}

} // namespace

std::string loader_list(const Path &given, const std::string &program, const std::string &target)
{
    const int machine = machine_of(target);
    const Path tree = fs::absolute(given);
    for (const Path &file : {guest_path(tree, loader_of(target)), guest_path(tree, program)})
        if (!is_file(file) || elf_machine(file) != machine)
            fail("Missing " + short_name(target) + " loader or executable: " + program);
    // LD_* is set only inside the tree, after the tools of this computer have started. With LD_WARN and LD_BIND_NOW,
    // glibc's trace mode also checks the symbols that are looked up later, and ends before the program itself starts.
    // --list alone doesn't do that, and misses symbols that an old library doesn't have.
    Words words = guest_runner(tree);
    for (const char *word : {"/bin/busybox", "env", "LD_TRACE_LOADED_OBJECTS=1", "LD_WARN=1", "LD_BIND_NOW=1", loader_of(target),
                             "--inhibit-cache", program.c_str()})
        words.push_back(word);
    const Said said = ask({.words = words, .without = loader_variables()});
    // The trace mode may end with 0 even though a symbol or a version is missing, so its text counts as well.
    const Words errors = lines(said.errors);
    bool wrong = said.code || std::any_of(errors.begin(), errors.end(), [](const std::string &line) {
        return !strip(line).empty() && !only_a_warning(line);
    });
    for (const char *sign : {"not found", "undefined symbol:", "symbol lookup error:", "error while loading"})
        wrong = wrong || has(said.output, sign);
    if (wrong)
        fail("Target loader dependency check failed: " + program + "\n" + said.output + said.errors);
    return said.output + said.errors;
}

size_t verify_core_loader(const Path &tree, const std::string &target, const Words &installed_later)
{
    const int machine = machine_of(target);
    std::set<std::string> programs = {"/bin/busybox", "/usr/bin/dbus-daemon", "/usr/bin/gdbus", "/usr/bin/mount", "/usr/bin/umount"};
    for (const std::string &later : installed_later)
        programs.erase("/" + later);
    for (const char *name : {"lib/systemd/systemd", "lib/systemd/systemd-udevd", "lib/systemd/systemd-journald",
                             "lib/systemd/systemd-logind", "lib/systemd/systemd-tmpfiles", "bin/systemctl", "bin/udevadm",
                             "bin/journalctl", "bin/loginctl"})
        if (is_file(tree / "usr" / name))
            programs.insert(std::string("/usr/") + name);
    for (const char *folder : {"System/Services", "System/Applications"})
        for (const Path &path : everything_in(tree / folder))
            if (is_file(path) && may_run(path) && elf_machine(path) == machine)
                programs.insert("/" + path_below(path, tree));
    for (const std::string &program : programs)
        for (const std::string &line : lines(loader_list(tree, program, target)))
            if (has(line, "no version information available"))
                say("Loader warning: " + line);
    return programs.size();
}

Json verify_mesa_runtime(const Path &given, const Path &given_record)
{
    const Path tree = existing(given);
    Json record;
    try {
        record = Json::parse(read(given_record.empty() ? tree / mesa_record : given_record));
    } catch (const std::exception &) {
        fail("Missing or invalid target Mesa build record; build Mesa and assemble rootfs before packing");
    }
    const Json *display = record.find("bind_wayland_display");
    if (!one_of("wayland", record.words("platforms")) || !one_of("virgl", record.words("drivers")) || !display || !(*display == Json(true)))
        fail("Mesa runtime lacks required Wayland, VirGL or compositor display binding support");
    const Json *libraries = record.find("libraries");
    if (!libraries || libraries->members.size() != mesa_libraries.size()
        || !std::all_of(mesa_libraries.begin(), mesa_libraries.end(), [&](const std::string &name) { return libraries->find(name); }))
        fail("Mesa build record is missing a required runtime library");
    for (const auto &[name, sum] : libraries->members) {
        const Path library = existing(tree / name);
        if (!below(library, tree))
            fail("Mesa library escapes the runtime tree: " + name);
        if (sha256_of_file(library) != sum.text)
            fail("Mesa runtime differs from its verified target install: " + name);
    }
    return record;
}
