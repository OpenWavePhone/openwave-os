#include "engine.h"

#include "programs.h"

#include <algorithm>
#include <set>

#include <glob.h>

const std::vector<Part> web_engine = {
    {"usr/lib64/libWPEWebKit-2.0.so.1", "lib64/libWPEWebKit-2.0.so.1"},
    {"usr/libexec/wpe-webkit-2.0/WPEWebProcess", "sbin/WPEWebProcess"},
    {"usr/libexec/wpe-webkit-2.0/WPENetworkProcess", "sbin/WPENetworkProcess"},
    {"usr/libexec/wpe-webkit-2.0/WPEGPUProcess", "sbin/WPEGPUProcess"},
    {"usr/libexec/gstreamer-1.0/gst-plugin-scanner", "sbin/gst-plugin-scanner"},
    {"usr/lib64/wpe-webkit-2.0/injected-bundle/libWPEInjectedBundle.so", "plugins/wpe-webkit-2.0/injected-bundle/libWPEInjectedBundle.so"},
    {"usr/lib64/gstreamer-1.0/*.so", "plugins/gstreamer-1.0/"},
    {"usr/lib64/gio/modules/*.so", "plugins/gio/modules/", true},
    {"usr/lib64/qt6/qml/org/wpewebkit/qtwpe/*", "qml/org/wpewebkit/qtwpe/"},
    {"usr/share/icu/*/icudt*.dat", "share/data/icu/"},
};

namespace {

std::vector<Path> matches(const Path &tree, const std::string &pattern)
{
    glob_t list{};
    std::vector<Path> found;
    if (::glob((tree / pattern).c_str(), 0, nullptr, &list) == 0)
        found.assign(list.gl_pathv, list.gl_pathv + list.gl_pathc);
    ::globfree(&list);
    std::sort(found.begin(), found.end());
    return found;
}

void set_runpath(const std::string &patchelf, const std::string &installed_as, const Path &file)
{
    const std::string wanted = installed_as + "/lib64:/usr/lib64:/usr/lib";
    if (join(read_elf(file).runpaths, ":") != wanted)
        run({.words = {patchelf, "--set-rpath", wanted, file}});
}

void place(const Path &from, const Path &to)
{
    make_folders(to.parent_path());
    remove_file(to);
    copy_over(from, to);
    set_mode(to, to.parent_path().filename() == "sbin" ? 0755 : 0644);
}

std::vector<Path> programs_in(const Path &bundle)
{
    std::vector<Path> found;
    for (const std::string &folder : engine_folders)
        for (const Path &path : everything_in(bundle / folder))
            if (is_elf(path))
                found.push_back(path);
    std::sort(found.begin(), found.end());
    return found;
}

} // namespace

std::vector<Path> add_engine(const Path &bundle, const std::string &installed_as, const std::vector<Path> &trees, const std::string &patchelf,
                             const std::vector<Part> &parts)
{
    std::vector<Path> copied;
    for (const Part &part : parts) {
        const bool into_folder = ends(part.to, "/");
        const Path to = bundle / (into_folder ? part.to.substr(0, part.to.size() - 1) : part.to);
        std::vector<Path> found;
        for (const Path &tree : trees)
            if (found = matches(tree, part.from); !found.empty())
                break;
        if (found.empty()) {
            const bool there = into_folder ? is_folder(to) && !names_in(to).empty() : fs::exists(to);
            if (there || part.optional)
                continue;
            fail("Engine file not found in any runtime tree: " + part.from);
        }
        for (const Path &from : found) {
            const Path copy = into_folder ? to / from.filename() : to;
            if (fs::exists(copy))
                continue;
            place(from, copy);
            copied.push_back(copy);
        }
    }
    for (const Path &path : programs_in(bundle))
        set_runpath(patchelf, installed_as, path);
    return copied;
}

std::vector<Path> add_engine_libraries(const Path &bundle, const std::string &installed_as, const std::map<std::string, Path> &libraries,
                                       const std::vector<Path> &base, const std::function<Words(const Path &)> &needed,
                                       const std::string &patchelf)
{
    std::vector<Path> copied, waiting = programs_in(bundle);
    std::set<Path> seen;
    const Path own = bundle / "lib64";
    make_folders(own);
    while (!waiting.empty()) {
        const Path path = waiting.back();
        waiting.pop_back();
        if (!seen.insert(path).second)
            continue;
        for (const std::string &name : needed(path)) {
            if (is_file(own / name) || is_file(bundle / "lib" / name)
                || std::any_of(base.begin(), base.end(), [&](const Path &folder) { return is_file(folder / name); }))
                continue;
            const auto library = libraries.find(name);
            if (library == libraries.end())
                fail(path_below(path, bundle) + " needs " + name + ", which neither /usr nor any runtime tree provides");
            place(library->second, own / name);
            set_runpath(patchelf, installed_as, own / name);
            copied.push_back(own / name);
            waiting.push_back(own / name);
        }
    }
    return copied;
}
