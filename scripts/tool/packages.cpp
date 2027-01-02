#include "packages.h"

#include "programs.h"

#include <algorithm>
#include <cstdio>
#include <set>

#include <sys/stat.h>

namespace {

constexpr const char *database = "/usr/lib/sysimage/rpm";

// Files that an earlier layout installed on its own, and that one of the packages has now
void remove_former_files(const Path &tree, const Json &packages, const Words &names)
{
    for (const std::string &name : names) {
        const Json *package = packages.find(name);
        if (!package)
            continue;
        for (const std::string &file : package->words("replaces_paths")) {
            const Path path = tree / file;
            if (is_link(path) || is_file(path)) {
                remove_file(path);
                say("removed legacy " + file);
            } else if (is_folder(path) && names_in(path).empty()) {
                remove_tree(path);
                say("removed legacy directory " + file);
            }
        }
    }
}

// A package leaves a setting alone that someone changed, and puts its own beside it. Here nobody has used the system yet:
// the other one only comes from an older version, in the system that the tree was made from.
void use_new_settings(const Path &tree, const Words &names, const std::map<std::string, std::string> &settings)
{
    for (const std::string &name : names) {
        const std::string files = answer({.words = {"unshare", "-Ur", "rpm", "--root", tree, "--dbpath", database, "-qc", name}, .with = settings});
        for (const std::string &file : lines(files)) {
            const Path path = tree / file.substr(std::min<size_t>(1, file.size())), fresh = path.string() + ".rpmnew";
            if (!starts(file, "/") || !is_file(fresh))
                continue;
            std::filesystem::rename(fresh, path);
            say("replaced an older " + file);
        }
    }
}

// Enables what the packages' presets enable. Nothing is started: the system in the tree isn't running.
void apply_presets(const Path &tree, const Words &names, const std::map<std::string, std::string> &settings)
{
    Words system, user;
    for (const std::string &name : names) {
        const std::string files = answer({.words = {"unshare", "-Ur", "rpm", "--root", tree, "--dbpath", database, "-ql", name}, .with = settings});
        for (const std::string &file : fields(files)) {
            Words *const units = starts(file, "/usr/lib/systemd/system-preset/") ? &system
                : starts(file, "/usr/lib/systemd/user-preset/")                  ? &user
                                                                                 : nullptr;
            if (!units || !ends(file, ".preset"))
                continue;
            for (const std::string &line : lines(read(tree / file.substr(1))))
                if (const Words parts = fields(line); parts.size() == 2 && parts[0] == "enable")
                    units->push_back(parts[1]);
        }
    }
    for (const auto &[units, global] : {std::pair{system, false}, std::pair{user, true}}) {
        if (units.empty())
            continue;
        Words words = {"systemctl", "--root=" + tree.string()};
        if (global)
            words.push_back("--global");
        words.push_back("preset");
        words.insert(words.end(), units.begin(), units.end());
        run({.words = words});
    }
}

} // namespace

Json package_list()
{
    Json list = Json::parse(read(root() / "packaging/packages.json"));
    for (const std::string &entry : split(variable("OPENWAVE_PACKAGE_REGISTRIES"), ':')) {
        if (entry.empty())
            continue;
        const Path file = existing(entry);
        Json more = Json::parse(read(file));
        for (auto &[name, package] : more["packages"].members) {
            if (list["packages"].find(name))
                fail(file.string() + ": redefines the package " + name);
            package["spec"] = (file.parent_path() / package.word("spec")).string();
            package["build"]["path"] = (file.parent_path() / package["build"].word("path")).string();
            list["packages"][name] = package;
        }
    }
    return list;
}

void install_packages(const Path &given, const Path &folder, const Words &chosen, const std::string &rpm)
{
    const Path tree = real(given);
    if (!is_folder(tree))
        fail("No such root: " + tree.string());
    const Json list = package_list(), &packages = *list.find("packages");
    Words names = chosen;
    if (names.empty())
        for (const auto &[name, package] : packages.members)
            if (!package.is("optional") || one_of(name, split(variable("OPENWAVE_OPTIONAL_PACKAGES"), ':')))
                names.push_back(name);
    // A user namespace is enough to install files of root. The image step sets their real owners.
    Words words = {"unshare", "-Ur", "rpm", "--root", tree, "--dbpath", database, "-U", "--replacepkgs", "--noscripts", "--nosignature"};
    for (const std::string &name : names) {
        const std::vector<Path> found = files_like(folder, name + "-[0-9]*.rpm");
        if (found.empty())
            fail("No RPM for " + name + " in " + folder.string() + "; run scripts/openwave-tool build-rpms");
        words.push_back(found.back());
    }
    const auto place = rpm_folder(rpm);
    if (!place && !find_program("rpm"))
        fail("rpm not found; set OPENWAVE_HOST_RPM to a directory with usr/bin/rpm");
    const auto settings = rpm_settings(place);
    remove_former_files(tree, packages, names);
    say("+ " + join(words, " "));
    run({.words = words, .with = settings});
    use_new_settings(tree, names, settings);
    apply_presets(tree, names, settings);
}

int install_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool install-rpms --root FOLDER --rpms FOLDER [--host-rpm FOLDER] [PACKAGE...]\n"
                           "Installs OpenWave's packages into a tree that isn't running. Without a PACKAGE: all of them, apart from the\n"
                           "optional ones, which OPENWAVE_OPTIONAL_PACKAGES can name (with a colon between them).");
    const std::string tree = options.needed("--root"), folder = options.needed("--rpms"), rpm = options.value("--host-rpm");
    install_packages(tree, folder, options.rest(0, 1000), rpm);
    return 0;
}

// Making the packages

namespace {

// Completes the stage of a package with files from the sysroot
class Finisher {
public:
    Finisher(const std::string &name, const Path &stage, const Path &sysroot) : name(name), stage(stage), sysroot(sysroot) {}

    // Adds the package's own libraries and data, and takes out what it must not have. Every library that a program needs
    // has to be in "libraries" (the package brings it) or in "base_provided" (the system has it).
    void finish(const Json &build)
    {
        static const Words glibc = {"libc.so", "libm.so", "ld-linux", "libdl", "libpthread", "librt", "libgcc_s", "libresolv", "libutil",
                                    "libanl", "libnss"};
        for (const std::string &file : build.words("sysroot_files"))
            add_from_sysroot(file);
        const Words own = build.words("libraries"), provided = build.words("base_provided");
        std::vector<Path> waiting;
        for (const std::string &file : build.words("elf"))
            waiting.push_back(stage / file);
        std::set<Path> seen;
        while (!waiting.empty()) {
            const Path program = waiting.back();
            waiting.pop_back();
            if (!seen.insert(program).second)
                continue;
            if (!fs::exists(program))
                fail(name + ": " + path_below(program, stage) + " is missing from the stage");
            for (const std::string &library : read_elf(program).needed) {
                if (one_of(library, provided)
                    || std::any_of(glibc.begin(), glibc.end(), [&](const std::string &part) { return starts(library, part); }))
                    continue;
                if (fs::exists(stage / "usr/lib64" / library))
                    waiting.push_back(existing(stage / "usr/lib64" / library));
                else if (one_of(library, own))
                    waiting.push_back(copy_library(library));
                else
                    fail(name + ": " + program.filename().string() + " needs " + library
                         + ", which is neither bundled nor provided by the platform");
            }
        }
        for (const std::string &file : build.words("prune"))
            remove_tree(stage / file);
    }

private:
    // A library with the links that lead to it, from the sysroot into the stage. Returns the file itself.
    Path copy_library(const std::string &name)
    {
        for (const char *folder : {"usr/lib64", "usr/lib", "lib64", "lib"}) {
            Path current = sysroot / folder / name;
            if (!present(current))
                continue;
            for (int links = 0; links < 40; ++links) {
                const Path to = stage / folder / current.filename();
                make_folders(to.parent_path());
                remove_file(to);
                if (!is_link(current)) {
                    copy_over(current, to);
                    set_mode(to, 0755);
                    return to;
                }
                const std::string next = link_target(current);
                make_link(next, to);
                current = current.parent_path() / next;
            }
        }
        fail(name + " is not in the sysroot");
    }

    void add_from_sysroot(const std::string &file)
    {
        const Path source = sysroot / file, to = stage / file;
        if (!fs::exists(source))
            fail(name + ": " + file + " is not in the sysroot");
        if (!is_folder(source)) {
            make_folders(to.parent_path());
            copy_over(source, to);
            set_mode(to, 0644);
            return;
        }
        copy_tree(source, to, false);
        set_mode(to, 0755);
        for (const Path &path : everything_in(to))
            if (!is_link(path))
                set_mode(path, is_folder(path) ? 0755 : 0644);
    }

    const std::string name;
    const Path stage, sysroot;
};

// The words for rpmbuild. Two builds of the same files give the same package.
Words rpmbuild_words(const std::string &processor, const Path &top, const Path &stage, const Path &macros, const std::string &version,
                     const std::string &release, const Path &spec)
{
    Words words = {"-bb", "--target", processor};
    for (const std::string &macro : {"_ow_macros " + macros.string(), "_topdir " + top.string(), "_ow_stage " + stage.string(),
                                     "_ow_version " + version, "_ow_release " + release, std::string("_rpmformat 4"),
                                     std::string("_binary_payload w9.gzdio"), std::string("_binary_filedigest_algorithm 8"),
                                     std::string("_buildhost openwave-build"), std::string("source_date_epoch_from_changelog 0"),
                                     std::string("use_source_date_epoch_as_buildtime 1"), std::string("_source_date_epoch 1700000000")})
        words.insert(words.end(), {"--define", macro});
    words.push_back(spec);
    return words;
}

class Builder {
public:
    Builder(std::string target, std::string release, Path output, std::map<std::string, std::string> settings)
        : target(std::move(target)), processor(cut(this->target, "-").first), release(std::move(release)), output(std::move(output)),
          settings(std::move(settings)), sdk(variable("OPENWAVE_SDK", root() / "toolchain")), sysroot(sdk / "sysroot" / this->target)
    {
    }

    void make(const std::string &name, const Json &package)
    {
        stage = root() / "out/rpm-stage" / target / name;
        remove_tree(stage);
        make_folders(stage);
        const Json &build = *package.find("build");
        const std::string type = build.word("type");
        const Path source = root() / build.word("path");
        if (type == "tree")
            copy_tree(source, stage, true);
        else if (type == "make")
            with_make(build, source);
        else if (type == "meson")
            with_meson(name, source);
        else if (type == "cmake")
            with_cmake(name, build, source);
        else
            fail(name + ": unknown build type " + type);
        Finisher(name, stage, sysroot).finish(build);
        pack(name, package);
    }

private:
    void with_make(const Json &build, const Path &source)
    {
        show_and_run({.words = {"make", "-C", source, "-j" + variable("OPENWAVE_BUILD_JOBS", "4")}});
        show_and_run({.words = {"make", "-C", source, "install", "DESTDIR=" + stage.string()}});
        if (const Json *files = build.find("files"))
            for (const auto &[from, to] : files->members) {
                make_folders((stage / to.text).parent_path());
                copy_over(root() / from, stage / to.text);
            }
    }

    void with_cmake(const std::string &name, const Json &build, const Path &source)
    {
        const Path toolchain = sdk / "cmake" / ("openwave-" + processor + ".cmake"), folder = root() / "out/cmake" / target / name;
        if (!is_file(toolchain))
            fail("Missing CMake toolchain file " + toolchain.string());
        if (build.is("prebuild"))
            show_and_run({.words = {"bash", root() / build.word("prebuild")}});
        Words words = {"cmake", "-S", source, "-B", folder, "-G", "Ninja", "-DCMAKE_TOOLCHAIN_FILE=" + toolchain.string(),
                       "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_INSTALL_PREFIX=/usr"};
        for (const std::string &word : build.words("cmake_args"))
            words.push_back(replace(word, "{root}", root().string()));
        show_and_run({.words = words});
        show_and_run({.words = {"cmake", "--build", folder}});
        Words components = build.words("components");
        if (components.empty())
            components.push_back("");
        for (const std::string &component : components) {
            words = {"cmake", "--install", folder};
            if (!component.empty())
                words.insert(words.end(), {"--component", component});
            show_and_run({.words = words, .with = {{"DESTDIR", stage}}});
        }
    }

    void with_meson(const std::string &name, const Path &source)
    {
        const Path cross = sdk / "cmake" / ("openwave-" + processor + ".ini"), folder = root() / "out/meson" / target / name;
        if (!is_file(cross))
            fail("Missing Meson cross file " + cross.string() + "; run cross/cross-files.sh");
        Words words = {"meson", "setup", folder, source, "--cross-file", cross, "--prefix", "/usr", "--libdir", "lib64",
                       "--buildtype", "release", "-Db_ndebug=true"};
        if (is_file(folder / "build.ninja"))
            words.push_back("--reconfigure");
        show_and_run({.words = words});
        show_and_run({.words = {"meson", "compile", "-C", folder}});
        show_and_run({.words = {"meson", "install", "-C", folder, "--no-rebuild", "--destdir", stage}});
    }

    void pack(const std::string &name, const Json &package)
    {
        const Path top = root() / "out/rpm-top" / target / name;
        remove_tree(top);
        make_folders(top);
        Words words = rpmbuild_words(processor, top, stage, root() / "cross/rpm/macros.openwave", package.word("version"), release,
                                     root() / package.word("spec"));
        words.insert(words.begin(), "rpmbuild");
        show_and_run({.words = words, .with = settings});
        make_folders(output);
        for (const Path &path : everything_in(top / "RPMS"))
            if (path.extension() == ".rpm") {
                copy_over(path, output / path.filename());
                say("built " + (output / path.filename()).string());
            }
    }

    const std::string target, processor, release;
    const Path output;
    const std::map<std::string, std::string> settings;
    const Path sdk, sysroot;
    Path stage;
};

} // namespace

int build_packages_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool build-rpms [--triple TRIPLE] [--output FOLDER] [--release NUMBER] [--host-rpm FOLDER] [PACKAGE...]\n"
                           "Compiles OpenWave's packages for the phone and makes RPM files of them, without installing anything here.\n"
                           "Use \"source env.sh --build\" first. Without a PACKAGE: all in packaging/packages.json.");
    const std::string triple = options.value("--triple", target()), rpm = options.value("--host-rpm");
    const Path output = options.value("--output", root() / "out/rpms" / triple);
    const std::string release = options.value("--release");
    Words names = options.rest(0, 1000);
    machine_of(triple);
    const Json list = package_list(), &packages = *list.find("packages");
    for (const std::string &name : names)
        if (!packages.find(name))
            options.refuse("Unknown package: " + name);
    if (names.empty())
        for (const auto &package : packages.members)
            names.push_back(package.first);
    const auto place = rpm_folder(rpm);
    if (!place && !find_program("rpmbuild"))
        fail("rpmbuild not found; set OPENWAVE_HOST_RPM to a directory with usr/bin/rpmbuild");
    const auto settings = rpm_settings(place);
    if (place)
        ::setenv("PATH", settings.at("PATH").c_str(), 1);
    Builder builder(triple, release.empty() ? list.find("release")->text : release, output, settings);
    for (const std::string &name : names)
        builder.make(name, *packages.find(name));
    return 0;
}

int build_rpm_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool build-rpm --name NAME --spec FILE --macros FILE --version VERSION --release NUMBER --arch NAME\n"
                           "           --sysroot FOLDER --work FOLDER --output FILE --depfile FILE --stamp FILE [--tree FOLDER] [--stage FOLDER]\n"
                           "           [--finish FILE]\n"
                           "Makes one package of files that the build has already, with the rpmbuild of the sysroot. --finish is a list like\n"
                           "\"build\" in packaging/packages.json.");
    const std::string name = options.needed("--name"), version = options.needed("--version"), release = options.needed("--release"),
                      processor = options.needed("--arch"), tree = options.value("--tree"), files = options.value("--stage"),
                      finish = options.value("--finish"), depfile = options.needed("--depfile"), stamp = options.needed("--stamp");
    const Path spec = options.needed("--spec"), macros = options.needed("--macros"), sysroot = options.needed("--sysroot"),
               work = options.needed("--work"), output = options.needed("--output"), stage = work / "stage", top = work / "top";
    options.rest(0, 0);
    remove_tree(stage);
    remove_tree(top);
    make_folders(stage);
    Words inputs = {spec, macros};
    for (const std::string &from : {tree, files})
        if (!from.empty())
            copy_tree(from, stage, true);
    if (!tree.empty())
        for (const Path &path : everything_in(tree))
            if (is_link(path) || is_file(path))
                inputs.push_back(path);
    if (!finish.empty())
        Finisher(name, stage, sysroot).finish(Json::parse(read(finish)));

    std::vector<Path> loaders = files_like(sysroot / "lib64", "ld-linux-*.so.*");
    if (loaders.empty())
        loaders = files_like(sysroot / "lib", "ld-linux-*.so.*");
    if (loaders.empty())
        fail(sysroot.string() + " has no program loader");
    Words start = rpmbuild_words(processor, top, stage, macros, version, release, spec);
    start.insert(start.begin(), {loaders.front(), "--library-path",
                                 join({sysroot / "usr/lib64", sysroot / "lib64", sysroot / "usr/lib"}, ":"), sysroot / "usr/bin/rpmbuild"});
    const Said said = ask({.words = start, .with = {{"RPM_CONFIGDIR", sysroot / "usr/lib/rpm"}}});
    if (said.code) {
        std::fputs((said.output + said.errors).c_str(), stderr);
        fail("rpmbuild failed with status " + std::to_string(said.code));
    }
    Words built;
    for (const Path &path : everything_in(top / "RPMS"))
        if (path.extension() == ".rpm")
            built.push_back(path);
    if (built.size() != 1 || Path(built[0]).filename() != output.filename())
        fail(name + ": expected " + output.filename().string() + ", found " + (built.empty() ? "nothing" : join(built, ", ")));
    make_folders(output.parent_path());
    write(output, read(built[0]));
    write_depfile(depfile, path_below(fs::absolute(output), fs::current_path()), inputs);
    write_if_changed(stamp, output.filename().string() + '\n');
    say(name + ": " + output.filename().string());
    return 0;
}
