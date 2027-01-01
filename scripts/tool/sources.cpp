// Gets the sources that OpenWave is built from: the Git submodules and what scripts/sources.json names
#include "base.h"
#include "digest.h"
#include "download.h"
#include "json.h"

#include <algorithm>
#include <cstdio>

namespace {

const Words shallow = {"llvm-project", "linux", "glibc"};
const std::string wraps = "gstreamer-wraps";

struct State {
    bool good;
    std::string text;
};
struct Source {
    std::string name;
    std::function<State()> get;
};

void start(const Words &words)
{
    if (const int code = status({.words = words}); code)
        fail(words[0] + " failed with status " + std::to_string(code));
}

std::string git(const Words &words)
{
    Words all = {"git"};
    all.insert(all.end(), words.begin(), words.end());
    return strip(ask({.words = all}).output);
}

bool has_files(const Path &folder)
{
    return is_folder(folder) && !names_in(folder).empty();
}

bool is_checkout(const Path &folder)
{
    return present(folder / ".git") && names_in(folder).size() > 1;
}

bool is_patched(const Path &folder, const std::string &patch)
{
    return ask({.words = {"patch", "-d", folder, "-p1", "-R", "-f", "-s", "--dry-run", "-i", root() / patch}}).code == 0;
}

void apply_patches(const Json &entry, const Path &folder)
{
    for (const std::string &patch : entry.words("patches"))
        start({"patch", "-d", folder, "-p1", "--forward", "-s", "-i", root() / patch});
}

Words submodules()
{
    Words paths;
    for (const std::string &line : lines(git({"config", "-f", root() / ".gitmodules", "--get-regexp", "\\.path$"})))
        paths.push_back(cut(line, " ").second);
    return paths;
}

State submodule(const std::string &path, bool only_check)
{
    const Path folder = root() / path;
    if (is_checkout(folder)) {
        const Words entry = fields(git({"-C", root(), "ls-tree", "HEAD", path}));
        const std::string wanted = entry.size() > 2 ? entry[2] : "", now = git({"-C", folder, "rev-parse", "HEAD"});
        if (now == wanted)
            return {true, "present"};
        return {false, "at " + now.substr(0, 10) + ", this tree records " + wanted.substr(0, 10) + "; left as it is"};
    }
    if (only_check)
        return {false, "missing"};
    if (has_files(folder) && !present(folder / ".git"))
        fail("the folder has files but is not a checkout");
    Words words = {"git", "-C", root(), "submodule", "update", "--init"};
    if (one_of(path, shallow))
        words.insert(words.end(), {"--depth", "1"});
    words.insert(words.end(), {"--", path});
    start(words);
    return {true, "fetched"};
}

State check_existing(const Json &entry, const Path &folder)
{
    if (entry.find("git")) {
        if (!present(folder / ".git"))
            return {false, "present but not a Git checkout; left as it is"};
        if (const std::string now = git({"-C", folder, "rev-parse", "HEAD"}); now != entry.word("commit"))
            return {false, "at " + now.substr(0, 10) + ", pinned " + entry.word("commit").substr(0, 10) + "; left as it is"};
    }
    for (const std::string &patch : entry.words("patches"))
        if (!is_patched(folder, patch))
            return {false, "present without " + patch + "; left as it is"};
    return {true, entry.find("git") ? "present" : "present, contents not rechecked"};
}

void fetch(const Json &entry, const Path &folder)
{
    make_folders(folder.parent_path());
    const TemporaryFolder work(folder.filename().string() + ".partial-", folder.parent_path());
    set_mode(work.path, 0755);
    const std::string tag = entry.word("tag"), name = "refs/tags/" + tag;
    start({"git", "init", "-q", work.path});
    start({"git", "-C", work.path, "remote", "add", "origin", entry.word("git")});
    start({"git", "-C", work.path, "fetch", "-q", "--depth", "1", "origin", tag.empty() ? entry.word("commit") : name + ":" + name});
    start({"git", "-C", work.path, "-c", "advice.detachedHead=false", "checkout", "-q", "--detach", tag.empty() ? "FETCH_HEAD" : name});
    if (const std::string now = git({"-C", work.path, "rev-parse", "HEAD"}); now != entry.word("commit"))
        fail(entry.word("git") + " gave " + now + ", pinned " + entry.word("commit"));
    apply_patches(entry, work.path);
    fs::rename(work.path, folder);
}

void download_archive(const Json &entry, const Path &archive)
{
    if (!is_file(archive))
        download(entry.word("url"), entry.word("sha256"), archive);
    else if (sha256_of_file(archive) != entry.word("sha256"))
        fail(archive.string() + " does not match the pinned checksum");
}

void unpack(const Json &entry, const Path &archive, const Path &folder)
{
    make_folders(folder.parent_path());
    const TemporaryFolder work(folder.filename().string() + ".partial-", folder.parent_path());
    set_mode(work.path, 0755);
    start({"tar", "--no-same-owner", "--no-same-permissions", "-xf", archive, "-C", work.path});
    Path top = work.path;
    if (entry.is("strip")) {
        const Words names = names_in(top);
        if (names.size() != 1 || !is_folder(top / names[0]))
            fail(archive.filename().string() + " does not hold a single top folder");
        top /= names[0];
    }
    apply_patches(entry, top);
    fs::rename(top, folder);
}

State source(const Json &entry, const std::string &triple, bool only_check)
{
    const Path archive = entry.find("archive") ? root() / replace(entry.word("archive"), "{triple}", triple) : Path();
    if (!entry.find("directory")) {
        const bool there = is_file(archive);
        if (!there && only_check)
            return {false, "missing"};
        download_archive(entry, archive);
        return {true, there ? "present" : "fetched"};
    }
    const Path folder = root() / entry.word("directory");
    if (has_files(folder))
        return check_existing(entry, folder);
    if (only_check)
        return {false, "missing"};
    for (const std::string &path : submodules())
        if (folder != root() / path && below(folder, root() / path) && !is_checkout(root() / path))
            fail("fetch the " + path + " submodule first");
    if (entry.find("git")) {
        fetch(entry, folder);
    } else {
        download_archive(entry, archive);
        unpack(entry, archive, folder);
    }
    return {true, "fetched"};
}

// GStreamer gets some of its parts itself. These are the ones that OpenWave uses.
State wrapped(const Json &entry, bool only_check)
{
    const Path project = root() / entry.word("directory"), parts = project / "subprojects";
    if (!is_folder(parts)) {
        if (only_check)
            return {false, "missing"};
        fail("fetch gstreamer first");
    }
    Words missing;
    for (const std::string &name : entry.words("names")) {
        if (!is_file(parts / (name + ".wrap")))
            fail(name + ".wrap is not part of this GStreamer");
        std::string folder = name;
        for (const std::string &line : lines(read(parts / (name + ".wrap"))))
            if (const auto [key, value] = cut(line, "="); strip(key) == "directory")
                folder = strip(value);
        if (!has_files(parts / folder))
            missing.push_back(name);
    }
    if (missing.empty())
        return {true, "present"};
    if (only_check)
        return {false, "missing " + join(missing, " ")};
    Words words = {"meson", "subprojects", "download", "--sourcedir", project};
    words.insert(words.end(), missing.begin(), missing.end());
    start(words);
    return {true, "fetched"};
}

} // namespace

void download(const std::string &url, const std::string &sum, const Path &archive)
{
    make_folders(archive.parent_path());
    const Path partial = archive.string() + ".partial";
    start({"curl", "-fL", "--retry", "3", "--silent", "--show-error", "--connect-timeout", "30", "--speed-limit", "10240", "--speed-time",
           "60", "--continue-at", "-", "-o", partial, url});
    if (const std::string found = sha256_of_file(partial); found != sum) {
        remove_file(partial);
        fail(url + " has checksum " + found + ", pinned " + sum);
    }
    fs::rename(partial, archive);
}

int sources_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool sync-sources [--check] [--only NAME]... [--skip NAME]...\n"
                           "Gets the submodules and the pinned third-party sources. With --check it only reports what is there.");
    const bool only_check = options.flag("--check");
    const Words only = options.values("--only"), skip = options.values("--skip");
    options.rest(0, 0);
    const Json list = Json::parse(read(root() / "scripts/sources.json"));
    const std::string triple = target();
    std::vector<Source> sources;
    for (const std::string &path : submodules())
        sources.push_back({path, [=] { return submodule(path, only_check); }});
    for (const Json &entry : list.find("sources")->items)
        sources.push_back({entry.word("name"), [&entry, triple, only_check] { return source(entry, triple, only_check); }});
    sources.push_back({wraps, [&] { return wrapped(*list.find("wraps"), only_check); }});
    for (const Words *names : {&only, &skip})
        for (const std::string &name : *names)
            if (std::none_of(sources.begin(), sources.end(), [&](const Source &each) { return each.name == name; }))
                options.refuse("unknown name: " + name);

    Words problems;
    for (const Source &each : sources) {
        if ((!only.empty() && !one_of(each.name, only)) || one_of(each.name, skip))
            continue;
        State state;
        try {
            state = each.get();
        } catch (const std::exception &problem) {
            state = {false, std::string("failed: ") + problem.what()};
        }
        say((state.good ? "ok  " : "!!  ") + each.name + ": " + state.text);
        if (!state.good)
            problems.push_back(each.name);
    }
    say("");
    if (!problems.empty()) {
        std::fprintf(stderr, "%zu need attention: %s\n", problems.size(), join(problems, " ").c_str());
        return 1;
    }
    say("All selected sources are in place.");
    return 0;
}
