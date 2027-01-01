// Copies of the SDK: one to build the system with, and an archive that works in any folder
#include "base.h"
#include "digest.h"
#include "json.h"
#include "parts.h"
#include "programs.h"

#include <algorithm>


namespace {

bool is_text(const std::string &data)
{
    return !has(std::string_view(data).substr(0, 4096), std::string_view("\0", 1));
}

} // namespace

int os_sdk_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool os-sdk [--target TRIPLE] [--refresh]\n"
                           "Makes out/os-sdk from toolchain/. Building the system puts libraries into its sysroot, so toolchain/ stays\n"
                           "as it is. --refresh makes it again.");
    const std::string target = options.value("--target", default_target);
    const bool again = options.flag("--refresh");
    options.rest(0, 0);
    const Path sdk = root() / "toolchain", copy = root() / "out/os-sdk", from = sdk / "sysroot" / target, to = copy / "sysroot" / target;
    const auto add_settings = [&] {
        for (const Path &folder : {sdk, copy})
            copy_over(root() / "scripts/sdk-env.sh", folder / "env.sh");
    };
    if (fs::exists(to) && !again) {
        add_settings();
        say(copy.string() + " exists already (use --refresh to recreate it); env.sh refreshed");
        return 0;
    }
    if (!is_folder(from / "usr/include"))
        fail("No sysroot to copy: " + from.string());
    remove_tree(copy);
    make_folders(copy / "sysroot");
    for (const char *name : {"bin", "lib", "libexec", "include", "doc", "metatypes", "mkspecs", "modules", "plugins", "qml", "sbom", "share"})
        if (fs::exists(sdk / name))
            make_link(path_below(sdk / name, copy), copy / name);
    copy_tree(from, to, true);
    copy_tree(sdk / "cmake", copy / "cmake", false);
    size_t changed = 0;
    for (const Path &file : everything_in(to)) {
        if (is_link(file) || !is_file(file) || fs::file_size(file) > 4 << 20)
            continue;
        const std::string text = read(file);
        if (has(text, from.string()) && is_text(text)) {
            write(file, replace(text, from.string(), to.string()));
            ++changed;
        }
    }
    for (const Path &file : everything_in(copy / "cmake"))
        if (file.extension() == ".ini")
            write(file, replace(read(file), from.string(), to.string()));
    add_settings();
    say("created " + copy.string() + ": " + std::to_string(changed) + " files re-pointed at the copy");
    return 0;
}

// A file of the SDK without the folder that it was made in
std::string relocatable(const std::string &path, std::string text, Words places)
{
    std::sort(places.begin(), places.end(), [](const std::string &one, const std::string &other) { return one.size() > other.size(); });
    const auto names_place = [&] { return std::any_of(places.begin(), places.end(), [&](const std::string &place) { return has(text, place); }); };
    const auto put = [&](const std::string &instead) {
        for (const std::string &place : places)
            text = replace(text, place, instead);
    };
    const auto each_line = [&](const std::function<std::string(const std::string &)> &change) {
        Words all = split(text, '\n');
        for (std::string &line : all)
            line = change(line);
        text = join(all, "\n");
    };
    if (!names_place())
        return text;
    const Path file = path, folder = file.parent_path();
    std::string up;
    for (auto part = folder.begin(); part != folder.end(); ++part)
        up += up.empty() ? ".." : "/..";
    if (up.empty())
        up = ".";
    const std::string name = file.filename(), kind = file.extension();
    if (kind == ".pc") {
        put("${pcfiledir}/" + up);
    } else if (kind == ".cmake") {
        // This one is compared with other paths, so it has to be without "..".
        each_line([&](const std::string &line) {
            if (!starts(line, "set(__qt_platform_initial_qt_host_path") || !ends(line, "\")"))
                return line;
            const auto [start, value] = cut(line, " \"");
            for (const std::string &place : places)
                if (starts(value, place))
                    return "get_filename_component(" + start.substr(4) + " \"${CMAKE_CURRENT_LIST_DIR}/" + up
                        + value.substr(place.size(), value.size() - place.size() - 2) + "\" ABSOLUTE)";
            return line;
        });
        put("${CMAKE_CURRENT_LIST_DIR}/" + up);
    } else if (kind == ".pri") {
        put("$$PWD/" + up);
    } else if (kind == ".spdx") {
        put("@SDK@");
    } else if (one_of(name, {"qmake", "qmake6", "qtpaths", "qtpaths6"})) {
        const std::string here = "script_dir_path=`(cd \"$script_dir_path\"; pwd)`\n";
        if (const size_t at = text.find(here); at != text.npos)
            text.insert(at + here.size(), "sdk_root=`(cd \"$script_dir_path/" + up + "\"; pwd)`\n");
        put("$sdk_root");
        each_line([](const std::string &line) {
            const std::string end = " -qtconf \"$script_dir_path/target_qt.conf\" $*";
            if (!starts(line, "$sdk_root/bin/") || !ends(line, end))
                return line;
            return "configuration=`mktemp`\n"
                   "sed \"s#@OPENWAVE_SDK@#$sdk_root#g\" \"$script_dir_path/target_qt.conf\" > \"$configuration\"\n"
                + line.substr(0, line.size() - end.size()) + " -qtconf \"$configuration\" \"$@\"\nstatus=$?\nrm -f \"$configuration\"\nexit $status";
        });
    } else if (name == "target_qt.conf") {
        put("@OPENWAVE_SDK@");
    } else if (name == "curl-config") {
        for (const std::string &place : places)
            text = replace(text, "echo '" + place + "/bin/clang'", "echo \"$(cd \"$(dirname \"$0\")/" + up + "\" && pwd)/bin/clang\"");
    } else {
        fail("no rule for making " + path + " independent of its location");
    }
    if (names_place())
        fail(path + " still names the build location after rewriting");
    return text;
}

// Every link has to lead to something inside the SDK. Returns how many there are.
size_t check_links(const Path &sdk)
{
    Words problems;
    size_t count = 0;
    for (const Path &link : everything_in(sdk)) {
        if (!is_link(link))
            continue;
        ++count;
        const std::string to = link_target(link), shown = path_below(link, sdk) + " -> " + to;
        const Path file = (link.parent_path() / to).lexically_normal();
        if (starts(to, "/"))
            problems.push_back("absolute link " + shown);
        else if (!below(file, sdk))
            problems.push_back("link leaves the SDK: " + shown);
        else if (!present(file))
            problems.push_back("broken link " + shown);
    }
    if (problems.empty())
        return count;
    problems.resize(std::min<size_t>(problems.size(), 20));
    fail("refusing to pack:\n  " + join(problems, "\n  "));
}

int pack_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool pack-sdk [--sdk FOLDER] [--target TRIPLE] [--output FILE]\n"
                           "Packs an SDK (out/os-sdk) into a tar.gz that works in any folder.");
    const Path sdk = real(options.value("--sdk", root() / "out/os-sdk"));
    const std::string target = options.value("--target", default_target), name = "openwave-sdk-" + target;
    const Path output = real(options.value("--output", root() / "out" / (name + ".tar.gz")));
    options.rest(0, 0);
    if (!is_folder(sdk / "sysroot" / target / "usr/include"))
        fail(sdk.string() + " has no sysroot for " + target);
    const size_t links = check_links(sdk);
    copy_over(root() / "scripts/sdk-env.sh", sdk / "env.sh");

    // The files are linked into a folder with the archive's name, and those that have to change are written anew.
    make_folders(output.parent_path());
    const TemporaryFolder work("." + name + "-", output.parent_path());
    const Path copy = work.path / name;
    run({.words = {"cp", "-al", "--", sdk, copy}});
    for (const char *file : {"cmake/openwave-x86_64.ini", "cmake/openwave-aarch64.ini", "share/openwave/relocate.json", "bin/openwave-sdk-relocate"})
        remove_file(copy / file);
    const Words places = {sdk, root() / "toolchain", root() / "out/os-sdk"};
    size_t changed = 0, embedded = 0;
    for (const Path &file : everything_in(copy)) {
        if (is_link(file) || !is_file(file) || fs::file_size(file) > 16 << 20)
            continue;
        const std::string text = read(file);
        if (std::none_of(places.begin(), places.end(), [&](const std::string &place) { return has(text, place); }))
            continue;
        if (!is_text(text)) {
            ++embedded;
            continue;
        }
        const Path fresh = file.string() + ".new";
        write(fresh, relocatable(path_below(file, copy), text, places));
        copy_details(file, fresh);
        fs::rename(fresh, file);
        ++changed;
    }
    say(std::to_string(links) + " symbolic links, all relative and inside the SDK; " + std::to_string(changed)
        + " files made independent of their location; " + std::to_string(embedded) + " binary files carry the build path only as an embedded string");
    const Path partial = output.string() + ".part";
    run({.words = {"tar", "--format=gnu", "--owner=0", "--group=0", "--numeric-owner", "--sort=name",
                   std::string("--use-compress-program=") + (find_program("pigz") ? "pigz" : "gzip") + " -6", "-cf", partial, "-C", work.path, name}});
    fs::rename(partial, output);
    say(output.string() + " (" + std::to_string(fs::file_size(output) / 1000000) + " MB)");
    return 0;
}

int compose_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool compose-tables --sysroot FOLDER --manifest FILE [--source FOLDER] [--license FILE]\n"
                           "Puts the tables for typing accents into a sysroot. Qt needs them besides the keyboard layouts. They are data\n"
                           "for every processor, and come from the package libx11-data unless --source names another place.");
    const Path sysroot = existing(options.needed("--sysroot")), list = options.needed("--manifest");
    const Path source = existing(options.value("--source", "/usr/share/X11/locale")), license = options.value("--license", "/usr/share/doc/libx11-data/copyright");
    options.rest(0, 0);
    if (below(source, sysroot) || below(sysroot, source))
        fail("Compose source and target sysroot must be separate trees");
    if (!is_file(source / "en_US.UTF-8/Compose") || !is_file(license))
        fail("Install libx11-data or supply its Compose source and license paths");
    std::vector<Path> tables;
    for (const Path &path : everything_in(source))
        if (path.filename() == "Compose")
            tables.push_back(path);
    std::sort(tables.begin(), tables.end());
    tables.insert(tables.begin(), {source / "compose.dir", source / "locale.alias"});
    std::vector<std::pair<Path, std::string>> files;
    for (const Path &path : tables) {
        if (!is_file(path) || !below(existing(path), source))
            fail("Invalid Compose input: " + path.string());
        files.emplace_back(path, "usr/share/X11/locale/" + path_below(path, source));
    }
    files.emplace_back(license, "usr/share/licenses/x11-compose/copyright");
    for (const auto &[from, to] : files)
        if (is_elf(existing(from)))
            fail("Compose data must not contain ELF objects: " + from.string());
    Json sums = Json::object();
    for (const auto &[from, to] : files) {
        make_folders((sysroot / to).parent_path());
        write(sysroot / to, read(from));
        set_mode(sysroot / to, 0644);
        sums[to] = sha256_of_file(sysroot / to);
    }
    make_folders(fs::absolute(list).parent_path());
    write(list, Json::object({{"source", source.string()}, {"files", sums}}).dump() + "\n");
    say("Installed " + std::to_string(tables.size()) + " Compose data files and their license into target SDK");
    return 0;
}
