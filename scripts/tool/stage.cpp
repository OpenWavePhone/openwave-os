// The steps that gather files for the image: merge-trees, install-files, sdk-headers, policy-stage, bundle-manifest and mesa-record
#include "../../cmake/bundle-manifest.h"
#include "commands.h"
#include "digest.h"
#include "json.h"

#include <algorithm>
#include <cstdlib>

#include <fnmatch.h>
#include <sys/stat.h>

namespace {

bool left_out(const std::string &path, const Words &patterns)
{
    return std::any_of(patterns.begin(), patterns.end(), [&](const std::string &each) { return ::fnmatch(each.c_str(), path.c_str(), 0) == 0; });
}

bool same(const Path &one, const Path &other)
{
    if (is_link(one) || is_link(other))
        return is_link(one) && is_link(other) && link_target(one) == link_target(other);
    return fs::file_size(one) == fs::file_size(other) && read(one) == read(other);
}

} // namespace

int merge_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool merge-trees --output FOLDER --depfile FILE --stamp FILE [--entry FOLDER[:BELOW]]... [--exclude PATTERN]...\n"
                           "Copies several trees into one. Two trees may only have the same file if its contents are the same.");
    const Path output = options.needed("--output");
    const std::string depfile = options.needed("--depfile"), stamp = options.needed("--stamp");
    const Words entries = options.values("--entry"), excludes = options.values("--exclude");
    options.rest(0, 0);
    remove_tree(output);
    make_folders(output);
    std::map<std::string, std::string> owners;
    Words inputs;
    Digest sum;
    for (const std::string &entry : entries) {
        const auto [folder, below] = cut(entry, ":");
        const Path top = below.empty() ? Path(folder) : Path(folder) / below;
        if (!is_folder(top))
            fail(top.string() + " is not a directory");
        const auto add = [&](const Path &source, const std::string &name) {
            const Path to = output / name;
            if (present(to)) {
                if (!same(source, to))
                    fail(name + " differs between " + owners[name] + " and " + entry);
            } else {
                make_folders(to.parent_path());
                if (is_link(source))
                    make_link(link_target(source), to);
                else
                    copy_over(source, to);
                owners[name] = entry;
                sum.add(name + '\0');
                is_link(source) ? sum.add(link_target(source)) : sum.add_file(source);
            }
            inputs.push_back(source);
        };
        walk(top, false, [&](const Path &each, Words &folders, Words &files) {
            const std::string here = each == top ? "" : path_below(each, top) + '/';
            const auto unwanted = [&](const std::string &name) { return left_out(here + name, excludes); };
            std::erase_if(folders, unwanted);
            std::erase_if(files, unwanted);
            std::sort(folders.begin(), folders.end());
            std::sort(files.begin(), files.end());
            for (const std::string &name : folders) {
                if (is_link(each / name)) {
                    add(each / name, here + name);
                } else if (!fs::exists(output / (here + name))) {
                    make_folders(output / (here + name));
                    copy_details(each / name, output / (here + name));
                }
            }
            for (const std::string &name : files)
                add(each / name, here + name);
        });
    }
    write_depfile(depfile, stamp, inputs);
    write_if_changed(stamp, sum.finish() + '\n');
    return 0;
}

int headers_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool sdk-headers --source FOLDER --destination FOLDER --depfile FILE --stamp FILE\n"
                           "Links the headers of OpenWave's libraries into one folder, DESTINATION/OpenWave.");
    const Path source = options.needed("--source"), folder = Path(options.needed("--destination")) / "OpenWave";
    const std::string depfile = options.needed("--depfile"), stamp = options.needed("--stamp");
    options.rest(0, 0);
    std::map<std::string, Path> headers;
    for (const Path &library : files_like(source, "libopenwave-*"))
        for (const Path &header : files_like(library, "*.h"))
            if (const auto [there, fresh] = headers.try_emplace(header.filename(), header); !fresh)
                fail("two SDK headers named " + there->first + ": " + there->second.string() + " and " + header.string());
    make_folders(folder);
    for (const std::string &name : names_in(folder))
        if (!headers.count(name))
            remove_file(folder / name);
    Words names, inputs;
    for (const auto &[name, header] : headers) {
        names.push_back(name);
        inputs.push_back(header);
        if (is_link(folder / name) && link_target(folder / name) == real(header))
            continue;
        remove_file(folder / name);
        make_link(real(header), folder / name);
    }
    write_depfile(depfile, stamp, inputs);
    write_if_changed(stamp, join(names, "\n") + '\n');
    return 0;
}

namespace {

// Compiles the GSettings schemas of all folders into one file, the only form that programs read
Words compile_schemas(const std::string &compiler, const Words &folders, const Path &to)
{
    std::map<std::string, std::string> found;
    Words files;
    for (const std::string &folder : folders)
        for (const Path &file : files_like(folder, "*.xml")) {
            if (const auto [there, fresh] = found.try_emplace(file.filename(), folder); !fresh)
                fail(there->first + " is in " + there->second + " and in " + folder);
            files.push_back(file);
        }
    const TemporaryFolder work;
    for (const std::string &file : files)
        write(work.path / Path(file).filename(), read(file));
    make_folders(to);
    run({.words = {compiler, "--strict", "--targetdir=" + to.string(), work.path}});
    set_mode(to / "gschemas.compiled", 0644);
    return files;
}

} // namespace

int files_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool install-files --stage FOLDER --depfile FILE --stamp FILE [--file FROM=TO]... [--program FROM=TO]...\n"
                           "           [--glob FOLDER=TO=PATTERN]... [--schemas FOLDER]... [--compile-schemas COMPILER=TO]\n"
                           "Fills a stage with single files. A --program is a file that can be started.");
    const Path stage = options.needed("--stage");
    const std::string depfile = options.needed("--depfile"), stamp = options.needed("--stamp"), compile = options.value("--compile-schemas");
    const Words files = options.values("--file"), programs = options.values("--program"), globs = options.values("--glob"),
                schemas = options.values("--schemas");
    options.rest(0, 0);
    struct Item {
        std::string from, to;
        mode_t mode;
    };
    std::vector<Item> items;
    for (const auto &[list, mode] : {std::pair{files, 0644}, std::pair{programs, 0755}})
        for (const std::string &item : list)
            items.push_back({cut(item, "=").first, cut(item, "=").second, mode_t(mode)});
    for (const std::string &item : globs) {
        const auto [folder, rest] = cut(item, "=");
        const auto [to, pattern] = cut(rest, "=");
        const std::vector<Path> found = files_like(folder, pattern);
        if (found.empty())
            fail("nothing matches " + pattern + " in " + folder);
        for (const Path &file : found)
            items.push_back({file, to + '/' + file.filename().string(), 0644});
    }
    remove_tree(stage);
    make_folders(stage);
    Words inputs;
    Digest sum;
    for (const Item &item : items) {
        const Path to = stage / item.to;
        if (!is_file(item.from))
            fail(item.from + " is missing");
        if (fs::exists(to))
            fail(item.to + " is installed twice");
        make_folders(to.parent_path());
        write(to, read(item.from));
        set_mode(to, item.mode);
        inputs.push_back(item.from);
        sum.add(item.to + '\0');
        sum.add_file(item.from);
    }
    if (!compile.empty()) {
        const auto [compiler, to] = cut(compile, "=");
        if (to.empty())
            options.refuse("--compile-schemas needs COMPILER=TO");
        for (const std::string &file : compile_schemas(compiler, schemas, stage / to)) {
            inputs.push_back(file);
            sum.add(Path(file).filename().string() + '\0');
            sum.add_file(file);
        }
    }
    write_depfile(depfile, stamp, inputs);
    write_if_changed(stamp, sum.finish() + '\n');
    return 0;
}

int policy_stage_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool policy-stage --work FOLDER --stage FOLDER --sysroot FOLDER --triple TRIPLE --depfile FILE --stamp FILE\n"
                           "           [--host-cc COMPILER] [--jobs NUMBER]\n"
                           "Compiles the SELinux policy into a stage of its own, with the libraries of a sysroot that isn't in an SDK.");
    const Path work = real(options.needed("--work")), stage = real(options.needed("--stage")), sysroot = real(options.needed("--sysroot"));
    const std::string triple = options.needed("--triple"), depfile = options.needed("--depfile"), stamp = options.needed("--stamp");
    ::setenv("OPENWAVE_HOST_CC", options.value("--host-cc", "/usr/bin/cc").c_str(), 1);
    ::setenv("OPENWAVE_BUILD_JOBS", options.value("--jobs", "4").c_str(), 1);
    ::unsetenv("OPENWAVE_POLICY_EXTENSIONS");
    options.rest(0, 0);
    const Path link = work / "sdk/sysroot" / triple;
    if (!is_link(link) || link_target(link) != sysroot) {
        make_folders(link.parent_path());
        remove_file(link);
        make_link(sysroot, link);
    }
    if (const int code = selinux_command({"--sdk", work / "sdk", "--target", triple, "--stage", stage, "--output", work / "build"}))
        return code;
    const Json manifest = Json::parse(read(work / "build/build-manifest.json"));
    Words inputs;
    for (const auto &input : manifest.find("inputs")->members)
        inputs.push_back(root() / input.first);
    std::sort(inputs.begin(), inputs.end());
    write_depfile(depfile, stamp, inputs);
    write_if_changed(stamp, manifest.word("policy_sha256") + '\n');
    return 0;
}

int bundle_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool bundle-manifest [--system] [--desktop FILE] Application.toml manifest.json\n"
                           "Makes the manifest and the desktop entry of an app. CMake projects do this with cmake/OpenWaveBundle.cmake.");
    const bool system = options.flag("--system");
    const std::string desktop = options.value("--desktop");
    const Words files = options.rest(2, 2);
    const Bundle bundle = make_bundle(read(files[0]), system);
    write(files[1], bundle.manifest);
    if (!desktop.empty() && !bundle.desktop_entry.empty())
        write(desktop, bundle.desktop_entry);
    return 0;
}

int mesa_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool mesa-record --sysroot FOLDER --build FOLDER --patches FOLDER --output FILE --depfile FILE\n"
                           "Writes down how Mesa was configured and what came out. assemble-rootfs compares the tree with it.");
    const Path sysroot = options.needed("--sysroot"), build = options.needed("--build"), patches = options.needed("--patches");
    const std::string output = options.needed("--output"), depfile = options.needed("--depfile");
    options.rest(0, 0);
    std::map<std::string, Json> chosen;
    for (const Json &option : Json::parse(read(build / "meson-info/intro-buildoptions.json")).items)
        if (const Json *value = option.find("value"))
            chosen[option.word("name")] = *value;
    const auto has_item = [&](const std::string &name, const std::string &item) {
        return std::any_of(chosen[name].items.begin(), chosen[name].items.end(), [&](const Json &each) { return each.text == item; });
    };
    if (!has_item("platforms", "wayland") || !has_item("legacy-wayland", "bind-wayland-display"))
        fail("Mesa was not configured with the Wayland platform and bind-wayland-display");
    Words inputs;
    Json libraries = Json::object(), sums = Json::object();
    for (const std::string name : {"libEGL.so.1", "libGLESv2.so.2", "libgbm.so.1"}) {
        const std::string file = is_file(sysroot / "usr/lib64" / name) ? "usr/lib64/" + name : "usr/lib/" + name;
        if (!is_file(sysroot / file))
            fail(name + " is not installed in " + sysroot.string());
        libraries[file] = sha256_of_file(sysroot / file);
        inputs.push_back(sysroot / file);
    }
    for (const Path &patch : files_like(patches, "*.patch")) {
        sums[patch.filename()] = sha256_of_file(patch);
        inputs.push_back(patch);
    }
    write_if_changed(output, Json::object({{"platforms", chosen["platforms"]}, {"drivers", chosen["gallium-drivers"]}, {"bind_wayland_display", true},
                                           {"libraries", libraries}, {"patches", sums}}).dump() + '\n');
    write_depfile(depfile, output, inputs);
    return 0;
}
