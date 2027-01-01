// external-build: compiles a project with the build system it came with, and adds what it installs to a shared folder
#include "external.h"
#include "digest.h"

#include <algorithm>
#include <cstdio>
#include <set>

#include <sys/stat.h>
#include <unistd.h>

namespace {

// The phone's compiler and its settings are given by name. These would be the ones of the computer.
const Words settings_of_this_computer = {
    "CC", "CXX", "AR", "AS", "LD", "NM", "RANLIB", "STRIP", "CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "CPATH", "C_INCLUDE_PATH",
    "CPLUS_INCLUDE_PATH", "CMAKE_TOOLCHAIN_FILE", "CMAKE_PREFIX_PATH", "PKG_CONFIG_PATH", "PKG_CONFIG_PATH_FOR_BUILD",
    "PKG_CONFIG_SYSROOT_DIR", "PKG_CONFIG_LIBDIR", "LLVM", "DESTDIR", "LD_LIBRARY_PATH"};

std::string without_leading(std::string text, char character)
{
    return text.erase(0, text.find_first_not_of(character));
}

Json as_json(const Installed &entry)
{
    switch (entry.kind) {
    case Installed::link: return Json::object({{"target", entry.text}, {"type", "symlink"}});
    case Installed::folder: return Json::object({{"mode", long(entry.mode)}, {"type", "dir"}});
    default: return Json::object({{"mode", long(entry.mode)}, {"sha256", entry.text}, {"size", entry.size}, {"type", "file"}});
    }
}

Json as_json(const Files &files)
{
    Json list = Json::object();
    for (const auto &[name, entry] : files)
        list.members.emplace_back(name, as_json(entry));
    return list;
}

// What a package installed, from its manifest. Nothing if there is none, or none that can be read.
Files files_of(const Path &manifest)
{
    Files files;
    if (!is_file(manifest))
        return files;
    try {
        const Json record = Json::parse(read(manifest));
        if (const Json *list = record.find("files"))
            for (const auto &[name, entry] : list->members) {
                const std::string type = entry.word("type");
                const Json *mode = entry.find("mode"), *size = entry.find("size");
                files[name] = {type == "symlink" ? Installed::link : type == "dir" ? Installed::folder : Installed::file,
                               mode ? unsigned(mode->number()) : 0, size ? static_cast<unsigned long>(size->number()) : 0,
                               type == "symlink" ? entry.word("target") : entry.word("sha256")};
            }
    } catch (const std::exception &) {
        return {};
    }
    return files;
}

// The files of a source, without Git's own. Links to folders and broken links don't count.
Words source_files(const Path &folder)
{
    Words found;
    walk(folder, false, [&](const Path &each, Words &folders, Words &files) {
        std::erase(folders, ".git");
        for (const std::string &name : files)
            if (name != ".wraplock" && fs::exists(each / name))
                found.push_back(each / name);
    });
    return found;
}

// make would take an object that lies in the source folder as up to date, whatever it was compiled for
bool is_object(const Path &path)
{
    const std::string name = path.filename();
    if (!ends(name, ".o") && !ends(name, ".lo"))
        return false;
    const std::string start = beginning(path, 64);
    return starts(start, "\x7f" "ELF") || has(start, "libtool object file");
}

} // namespace

void sync_source(const Path &source, const Path &copy, const Path &record)
{
    make_folders(copy);
    std::set<std::string> before, now;
    if (is_file(record)) {
        try {
            for (const Json &name : Json::parse(read(record)).items)
                before.insert(name.text);
        } catch (const std::exception &) {
            before.clear();
        }
    }
    const size_t start = source.string().size() + 1;
    for (const std::string &file : source_files(source)) {
        if (is_object(file))
            continue;
        const std::string name = file.substr(start);
        now.insert(name);
        const Path to = copy / name;
        const struct stat wanted = information(file);
        if (present(to)) {
            const struct stat there = information(to);
            if (there.st_size == wanted.st_size && there.st_mtim.tv_sec == wanted.st_mtim.tv_sec)
                continue;
            remove_tree(to);
        }
        make_folders(to.parent_path());
        if (is_link(file))
            make_link(link_target(file), to);
        else
            copy_over(file, to);
    }
    for (const std::string &name : before)
        if (!now.count(name) && (is_link(copy / name) || is_file(copy / name)))
            remove_file(copy / name);
    write_if_changed(record, Json(Words(now.begin(), now.end())).dump(0));
}

void drop_computed_features(const Path &cache, const Words &arguments)
{
    if (!is_file(cache))
        return;
    const auto name_of = [](const std::string &line) { return cut(cut(line, "=").first, ":").first; };
    Words given, kept;
    for (const std::string &argument : arguments)
        if (starts(argument, "-D"))
            given.push_back(name_of(argument.substr(2)));
    for (const std::string &line : lines(read(cache))) {
        const std::string name = name_of(line);
        if ((starts(name, "FEATURE_") || starts(name, "QT_FEATURE_")) && !one_of(name, given)) {
            while (!kept.empty() && starts(kept.back(), "//")) // the lines that describe it
                kept.pop_back();
            continue;
        }
        kept.push_back(line);
    }
    write(cache, join(kept, "\n") + '\n');
}

void retract(const Files &files, const Path &root, const Files &others)
{
    for (const auto &[name, entry] : files)
        if (entry.kind != Installed::folder && !others.count(name) && (is_link(root / name) || is_file(root / name)))
            remove_file(root / name);
}

void merge_files(const Path &from, const Path &root, const Files &files, const Files &before, const Files &others)
{
    make_folders(root);
    Files gone = before;
    for (const auto &file : files)
        gone.erase(file.first);
    retract(gone, root, others);
    for (const auto &[name, entry] : files) {
        const Path to = root / name;
        if (entry.kind == Installed::folder) {
            const bool fresh = !fs::exists(to);
            make_folders(to);
            if (fresh)
                set_mode(to, entry.mode);
            continue;
        }
        make_folders(to.parent_path());
        if (is_link(to) || is_file(to))
            remove_file(to);
        if (entry.kind == Installed::link)
            make_link(entry.text, to);
        else
            copy_over(from / name, to);
    }
}

void reconcile_folders(const Files &files, const Path &root, const FolderModes &others)
{
    for (const auto &[name, entry] : files) {
        const Path to = root / name;
        if (entry.kind != Installed::folder || is_link(to) || !is_folder(to))
            continue;
        const auto modes = others.find(name);
        if (modes != others.end() && std::any_of(modes->second.begin(), modes->second.end(), [&](unsigned mode) { return mode != entry.mode; }))
            continue;
        if (mode_of(to) != entry.mode)
            set_mode(to, entry.mode);
    }
}

namespace {

class Build {
public:
    explicit Build(Options &options)
        : kind(options.needed("--kind")), name(options.needed("--name")), given_source(tidy(options.needed("--source"))),
          work(tidy(options.needed("--work"))), root(tidy(options.needed("--install-root"))), prefix(options.value("--prefix", "/usr")),
          stamp(options.needed("--stamp")), manifest(options.needed("--manifest")), manifests(options.needed("--manifest-dir")),
          depfile(options.needed("--depfile")), depfile_mode(options.value("--depfile-mode", "walk")), jobs(options.value("--jobs", "4")),
          toolchain(options.value("--toolchain-file")), configure_script(options.value("--configure-script", "configure")),
          generator(options.value("--generator", "Ninja")), copy_source(options.flag("--copy-source")), in_place(options.flag("--in-place")),
          no_build(options.flag("--no-build")), configure_only(options.flag("--configure-only")), skip_install(options.flag("--skip-install")),
          no_destdir(options.flag("--no-destdir-variable")), overwrite(options.flag("--allow-overwrite")),
          private_root(options.flag("--private-root")), relocatable(options.flag("--relocatable")), keep_build(options.flag("--keep-build")),
          build_targets(options.values("--build-target")), install_targets(options.values("--install-target")),
          provides(options.values("--provides")), depfile_roots(options.values("--depfile-root")),
          create_if_missing(options.values("--create-if-missing")), env(options.values("--env")),
          configure_args(options.values("--configure-arg")), build_args(options.values("--build-arg")),
          install_args(options.values("--install-arg")), inputs(options.values("--input")), seeds(options.values("--seed")),
          install_files(options.values("--install-file")), remove(options.values("--remove")), symlinks(options.values("--symlink")),
          log(work / "external_build.log"), source(given_source)
    {
        if (!one_of(kind, {"cmake", "meson", "autotools", "make"}))
            options.refuse("--kind is cmake, meson, autotools or make");
        if (!one_of(depfile_mode, {"walk", "none"}))
            options.refuse("--depfile-mode is walk or none");
    }

    void run_all()
    {
        if (!is_folder(source))
            fail("source directory missing: " + source.string());
        if (kind == "autotools" && !is_file(source / configure_script))
            fail("configure script missing: " + (source / configure_script).string());
        make_folders(work);
        if ((kind == "make" || copy_source) && !in_place) {
            source = work / "src";
            sync_source(given_source, source, work / "src.files.json");
            for (const std::string &seed : seeds) {
                const auto [from, to] = cut(seed, "=");
                if (!is_file(source / to) || read(source / to) != read(from)) {
                    make_folders((source / to).parent_path());
                    write(source / to, read(from));
                }
            }
        }
        for (const std::string &item : env) {
            const auto [variable, value] = cut(expand(item), "=");
            settings[variable] = value;
        }
        // In a cross build Meson looks for the computer's own tools in this variable only.
        if (kind == "meson" && settings.count("PKG_CONFIG_PATH"))
            settings.try_emplace("PKG_CONFIG_PATH_FOR_BUILD", settings["PKG_CONFIG_PATH"]);
        if (kind != "make")
            configure_if_needed();
        if (configure_only) {
            say(name + ": configured");
            return;
        }
        const Path installed = build_and_install();
        publish(installed);
    }

private:
    Files files_of_others() const
    {
        Files files;
        if (!private_root)
            for (const Path &other : files_like(manifests, "*.json"))
                if (other.stem() != name)
                    for (const auto &[file, entry] : files_of(other))
                        if (entry.kind != Installed::folder) {
                            files[file] = entry;
                            owners[file] = other.stem();
                        }
        return files;
    }

    FolderModes folders_of_others() const
    {
        FolderModes modes;
        if (!private_root)
            for (const Path &other : files_like(manifests, "*.json"))
                if (other.stem() != name)
                    for (const auto &[file, entry] : files_of(other))
                        if (entry.kind == Installed::folder)
                            modes[file].insert(entry.mode);
        return modes;
    }

    std::string expand(std::string text) const
    {
        text = replace(text, "@DESTDIR@", (work / "destdir").string());
        text = replace(text, "@WORK@", work.string());
        text = replace(text, "@SOURCE@", source.string());
        text = replace(text, "@PATH@", variable("PATH"));
        if (has(text, "@BUILD@"))
            text = replace(text, "@BUILD@", strip(answer({.words = {source / "scripts/config.guess"}})));
        return text;
    }

    Words expanded(const Words &list) const
    {
        Words result;
        for (const std::string &item : list)
            result.push_back(expand(item));
        return result;
    }

    void start(Words words, const Words &more = {}, const Path &folder = {}, const std::string &destination = {})
    {
        words.insert(words.end(), more.begin(), more.end());
        auto with = settings;
        if (!destination.empty())
            with["DESTDIR"] = destination;
        run_logged({.words = words, .with = with, .without = settings_of_this_computer, .folder = folder}, log);
    }

    // Changes when the project has to be configured again
    std::string signature() const
    {
        const auto text = [](const Words &words) { return Json(words).dump(0); };
        Words parts = {kind, given_source, prefix, toolchain, copy_source ? "True" : "False", text(env), text(configure_args),
                       text(install_args), text(build_args)};
        if (generator != "Ninja")
            parts.push_back(generator);
        Digest sum;
        for (const std::string &part : parts)
            sum.add(part + '\0');
        Words files = inputs;
        files.insert(files.begin(), toolchain);
        for (const std::string &file : files)
            if (!file.empty() && is_file(file))
                sum.add(sha256_of_file(file));
        return sum.finish();
    }

    void configure_if_needed()
    {
        const Path file = work / "configure.signature";
        const std::string wanted = signature();
        if (is_file(file) && read(file) == wanted)
            return;
        retract(files_of(manifest), root, files_of_others());
        if (keep_build)
            drop_computed_features(work / "build/CMakeCache.txt", configure_args);
        else
            remove_tree(work / "build");
        const Path build = build_folder();
        const Words more = expanded(configure_args);
        if (kind == "cmake") {
            Words words = {"cmake", "-S", source, "-B", build, "-G", generator, "-DCMAKE_INSTALL_PREFIX=" + prefix};
            if (!toolchain.empty())
                words.push_back("-DCMAKE_TOOLCHAIN_FILE=" + toolchain);
            start(words, more);
        } else if (kind == "meson") {
            Words words = {"meson", "setup", build, source, "--prefix=" + prefix};
            if (!toolchain.empty())
                words.push_back("--cross-file=" + toolchain);
            start(words, more);
        } else {
            make_folders(build);
            start({source / configure_script, "--prefix=" + prefix}, more, build);
        }
        write(file, wanted);
    }

    Path build_folder() const
    {
        return kind == "make" || (kind == "autotools" && copy_source) ? source : work / "build";
    }

    Path build_and_install()
    {
        const Path build = build_folder(), installed = work / "destdir";
        remove_tree(installed);
        make_folders(installed);
        const Words building = expanded(build_args), installing = expanded(install_args);
        if (kind == "cmake" && generator != "Ninja") {
            Words words = {"cmake", "--build", build, "--parallel", jobs};
            if (!building.empty())
                words.push_back("--");
            if (!no_build)
                start(words, building);
            if (!skip_install)
                start({"cmake", "--install", build}, installing, {}, installed);
        } else if (kind == "cmake" || kind == "meson") {
            if (!no_build)
                start({"ninja", "-C", build, "-j", jobs}, building);
            if (!skip_install)
                start({"ninja", "-C", build, "install"}, installing, {}, installed);
        } else {
            Words words = {"make", "-C", build, "-j", jobs};
            words.insert(words.end(), build_targets.begin(), build_targets.end());
            if (!no_build)
                start(words, building);
            words = {"make", "-C", build};
            words.insert(words.end(), install_targets.begin(), install_targets.end());
            if (install_targets.empty())
                words.push_back("install");
            if (!no_destdir)
                words.push_back("DESTDIR=" + installed.string());
            if (!skip_install)
                start(words, installing);
        }
        for (const std::string &item : install_files) {
            const auto [from, to] = cut(expand(item), "=");
            make_folders((installed / to).parent_path());
            copy_over(build / from, installed / to);
        }
        for (const std::string &item : symlinks) {
            const auto [link, to] = cut(expand(item), "=");
            make_folders((installed / link).parent_path());
            remove_file(installed / link);
            make_link(to, installed / link);
        }
        for (const std::string &file : remove)
            remove_file(installed / file);
        for (const std::string &item : create_if_missing) {
            const auto [file, text] = cut(item, "=");
            if (!fs::exists(installed / file)) {
                make_folders((installed / file).parent_path());
                write(installed / file, text + '\n');
            }
        }
        const std::string inside = without_leading(prefix, '/');
        if (relocatable && !inside.empty() && is_folder(installed / inside)) {
            const Path moved = work / "destdir-relocated";
            remove_tree(moved);
            fs::rename(installed / inside, moved);
            remove_tree(installed);
            fs::rename(moved, installed);
        }
        return installed;
    }

    static Files files_in(const Path &folder)
    {
        Files files;
        const size_t start = folder.string().size() + 1;
        for (const Path &path : everything_in(folder)) {
            Installed &entry = files[path.string().substr(start)];
            if (is_link(path)) {
                entry = {Installed::link, 0, 0, link_target(path)};
                continue;
            }
            const struct stat about = information(path);
            if (S_ISDIR(about.st_mode))
                entry = {Installed::folder, about.st_mode & 07777, 0, {}};
            else
                entry = {Installed::file, about.st_mode & 07777, static_cast<unsigned long>(about.st_size), sha256_of_file(path)};
        }
        return files;
    }

    void check_conflicts(const Files &files, const Files &others) const
    {
        Words conflicts;
        for (const auto &[file, entry] : files)
            if (const auto other = others.find(file); entry.kind != Installed::folder && other != others.end() && !(other->second == entry))
                conflicts.push_back(file + " (owned by " + owners.at(file) + ")");
        if (conflicts.empty() || overwrite)
            return;
        conflicts.resize(std::min<size_t>(conflicts.size(), 20));
        fail("install would overwrite files owned by other packages:\n  " + join(conflicts, "\n  "));
    }

    void publish(const Path &installed)
    {
        const Files files = files_in(installed), others = files_of_others(), before = files_of(manifest);
        check_conflicts(files, others);
        const bool complete = std::all_of(files.begin(), files.end(), [&](const auto &file) {
            return file.second.kind == Installed::folder || present(root / file.first);
        });
        const bool changed = before != files || !complete || !is_file(stamp);
        if (before != files || !complete)
            merge_files(installed, root, files, before, others);
        reconcile_folders(files, root, folders_of_others());
        Words absent;
        for (const std::string &file : provides)
            if (!files.count(file) && !fs::exists(root / file))
                absent.push_back(file);
        if (!absent.empty())
            fail(name + " did not provide: " + join(absent, ", "));
        const Json list = as_json(files);
        write_if_changed(manifest, Json::object({{"files", list}, {"kind", kind}, {"name", name}}).dump(1) + '\n');
        write_if_changed(stamp, sha256(list.dump(0)) + '\n');
        list_inputs();
        say(name + ": " + std::to_string(files.size()) + " entries " + (changed ? "installed" : "unchanged"));
    }

    void list_inputs() const
    {
        Words files;
        if (depfile_mode == "walk") {
            Words folders;
            for (const std::string &folder : depfile_roots)
                if (!starts(folder, "/"))
                    folders.push_back(given_source / folder);
            if (folders.empty())
                folders.push_back(given_source);
            for (const std::string &folder : depfile_roots)
                if (starts(folder, "/"))
                    folders.push_back(tidy(folder));
            for (const std::string &folder : folders) {
                if (is_file(folder)) {
                    files.push_back(folder);
                } else if (is_folder(folder)) {
                    const Words found = source_files(folder);
                    files.insert(files.end(), found.begin(), found.end());
                }
            }
            std::sort(files.begin(), files.end());
        }
        for (const std::string &input : inputs)
            files.push_back(tidy(input));
        write_depfile(depfile, stamp, files);
    }

    const std::string kind, name;
    const Path given_source, work, root;
    const std::string prefix, stamp;
    const Path manifest, manifests, depfile;
    const std::string depfile_mode, jobs, toolchain, configure_script, generator;
    const bool copy_source, in_place, no_build, configure_only, skip_install, no_destdir, overwrite, private_root, relocatable, keep_build;
    const Words build_targets, install_targets, provides, depfile_roots, create_if_missing, env, configure_args, build_args, install_args,
        inputs, seeds, install_files, remove, symlinks;
    const Path log;
    Path source;
    std::map<std::string, std::string> settings;
    mutable std::map<std::string, std::string> owners;
};

} // namespace

int external_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool external-build --kind KIND --name NAME --source FOLDER --work FOLDER --install-root FOLDER\n"
                           "           --stamp FILE --manifest FILE --manifest-dir FOLDER --depfile FILE [MORE OPTIONS]\n"
                           "Configures, compiles and installs a CMake, Meson, Autotools or Make project. What it installs goes into the\n"
                           "install root, which other projects share, and is listed in the manifest. build/templates/external_build.gni\n"
                           "starts this and has all the options.");
    Build build(options);
    options.rest(0, 0);
    build.run_all();
    return 0;
}
