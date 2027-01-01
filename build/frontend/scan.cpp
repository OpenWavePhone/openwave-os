#include "scan.h"
#include "digest.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <set>
#include <thread>

#include <dirent.h>
#include <fnmatch.h>
#include <unistd.h>

namespace {

const std::string no_repository = "(plain)"; // the files that belong to none

// Of a relative path. The names of paths are compared often here, and fs::path is slow.
std::string folder_of(const std::string &path)
{
    const size_t end = path.rfind('/');
    return end == std::string::npos ? "" : path.substr(0, end);
}

std::string name_of(const std::string &path)
{
    return path.substr(path.rfind('/') + 1);
}

std::string inside(const std::string &folder, const std::string &name)
{
    return folder.empty() ? name : folder + '/' + name;
}

std::string text_of(const Json &value)
{
    return value.dump(1, true) + '\n';
}

// Another build may read the file at the same time.
bool keep(const Path &file, const std::string &text)
{
    if (is_file(file) && read(file) == text)
        return false;
    make_folders(file.parent_path());
    const Path part = file.string() + ".tmp" + std::to_string(::getpid());
    write(part, text);
    fs::rename(part, file);
    return true;
}

// An object, or nothing if the file is missing or broken. WRONG is called for a broken one.
std::optional<Json> remembered(const Path &file, const std::function<void()> &wrong)
{
    if (!is_file(file))
        return std::nullopt;
    try {
        Json value = Json::parse(read(file));
        if (value.kind == Json::Kind::object)
            return value;
    } catch (const std::exception &) {
    }
    wrong();
    return std::nullopt;
}

const Json &member(const Json &object, std::string_view name)
{
    static const Json none;
    const Json *found = object.find(name);
    return found ? *found : none;
}

std::set<std::string> names_of(const Json &object)
{
    std::set<std::string> names;
    for (const auto &[name, value] : object.members)
        names.insert(name);
    return names;
}

std::set<std::string> without(const std::set<std::string> &all, const std::set<std::string> &others)
{
    std::set<std::string> left;
    std::set_difference(all.begin(), all.end(), others.begin(), others.end(), std::inserter(left, left.end()));
    return left;
}

// Which folders and files count. The lists are in discovery.json.
class Rules {
public:
    Rules() : all(Json::parse(read(root() / "build/frontend/discovery.json"))), marker(all.word("module_marker")) {}

    bool ignores(const std::string &path) const
    {
        if (is_below(path, allowed))
            return false;
        return one_of(name_of(path), names) || is_below(path, paths);
    }
    bool ignores_file(const std::string &path) const
    {
        const std::string name = name_of(path);
        return ignores(path) || std::any_of(patterns.begin(), patterns.end(), [&](const std::string &pattern) {
            return ::fnmatch(pattern.c_str(), name.c_str(), 0) == 0;
        });
    }
    bool only_commit(const std::string &repository) const { return is_below(repository, commits); }
    bool is_build_file(const std::string &path) const { return one_of(name_of(path), build_names) || has_end(path, build_ends) || one_of(path, watched); }
    bool is_source(const std::string &path) const { return has_end(path, source_ends); }

private:
    static bool is_below(const std::string &path, const Words &folders)
    {
        return std::any_of(folders.begin(), folders.end(), [&](const std::string &folder) { return path == folder || starts(path, folder + '/'); });
    }
    static bool has_end(const std::string &path, const Words &all)
    {
        return std::any_of(all.begin(), all.end(), [&](const std::string &end) { return ends(path, end); });
    }

    const Json all;

public:
    const std::string marker;
    const size_t workers = size_t(std::max(1L, member(all, "git_workers").number()));

private:
    const Words names = all.words("ignore_names"), paths = all.words("ignore_paths"), patterns = all.words("ignore_globs"),
                allowed = all.words("allow_generated"), commits = all.words("repo_only"), build_names = all.words("build_file_names"),
                build_ends = all.words("build_file_suffixes"), watched = all.words("watched_files"), source_ends = all.words("source_extensions");
};

// The names in "openwave_module("name") {" at the beginning of a line
Words modules_in(const std::string &text, const std::string &marker)
{
    std::string code;
    for (const std::string &line : lines(text))
        if (!starts(strip(line), "#"))
            code += line + '\n';
    const auto after_blanks = [&](size_t at) { return std::min(code.find_first_not_of(" \t\r\n", at), code.size()); };
    const auto take = [&](size_t &at, char wanted) { return at < code.size() && code[at] == wanted && ++at; };
    Words names;
    for (size_t at = 0; (at = code.find(marker + '(', at)) != std::string::npos;) {
        const size_t line = at ? code.rfind('\n', at - 1) + 1 : 0;
        const bool first = strip(code.substr(line, at - line)).empty();
        at = after_blanks(at + marker.size() + 1);
        if (!first || !take(at, '"'))
            continue;
        const size_t end = code.find('"', at);
        if (end == std::string::npos || end == at)
            continue;
        const std::string name = code.substr(at, end - at);
        at = after_blanks(end + 1);
        if (take(at, ')') && (at = after_blanks(at), take(at, '{')))
            names.push_back(name);
    }
    return names;
}

// Repositories

struct Repository {
    std::string path, kind;                                                    // "." is the source folder itself
    std::string commit, branch, edits;                                         // EDITS changes with every uncommitted edit
    bool looked_at = false;
    std::set<std::string> files;
    std::string problem;
};

std::string kind_of_repository(const Path &folder)
{
    const Path mark = folder / ".git";
    if (is_folder(mark))
        return "git";
    const std::string text = is_file(mark) ? strip(read(mark)) : "";
    if (!starts(text, "gitdir:"))
        return "invalid";
    return has(text, "/worktrees/") ? "worktree" : has(text, "/modules/") ? "submodule" : "gitfile";
}

Said git(const Path &folder, Words words)
{
    words.insert(words.begin(), {"git", "-C", folder});
    // Without the locks that "git status" would take to save what it found
    return ask({.words = words, .with = {{"GIT_OPTIONAL_LOCKS", "0"}, {"LC_ALL", "C"}}});
}

std::string git_says(const Path &folder, const Words &words)
{
    Said said = git(folder, words);
    if (said.code)
        fail("git " + join(words, " ") + " failed in " + folder.string() + ": " + strip(said.errors));
    return std::move(said.output);
}

// Parts that end with a zero byte
Words parts_of(const std::string &text)
{
    Words parts = split(text, '\0');
    if (parts.back().empty())
        parts.pop_back();
    return parts;
}

// Tracked files that are gone, though Git still lists them
Words deleted_in(const std::string &status)
{
    Words deleted;
    const Words entries = parts_of(status);
    for (size_t i = 0; i < entries.size(); ++i) {
        // "1 XY sub mH mI mW hH hI path", where Y is the state in the folder
        if (starts(entries[i], "1 ") && entries[i].size() > 3 && entries[i][3] == 'D') {
            size_t at = 0;
            for (int field = 0; field < 8 && at != std::string::npos; ++field)
                at = entries[i].find(' ', at) + 1;
            deleted.push_back(entries[i].substr(at));
        } else if (starts(entries[i], "2 ")) {
            ++i; // renamed: the earlier name follows
        }
    }
    return deleted;
}

void look_at(const Path &source, const Rules &rules, Repository &repository)
{
    if (repository.kind == "invalid") {
        repository.problem = "invalid .git metadata in " + repository.path;
        return;
    }
    const Path folder = repository.path == "." ? source : source / repository.path;
    try {
        const Said commit = git(folder, {"rev-parse", "--verify", "-q", "HEAD"}), branch = git(folder, {"symbolic-ref", "-q", "--short", "HEAD"});
        repository.commit = commit.code ? "unborn" : strip(commit.output);
        repository.branch = branch.code ? "detached" : strip(branch.output);
        if (rules.only_commit(repository.path))
            return;
        const Words files = parts_of(git_says(folder, {"ls-files", "-z", "--cached", "--others", "--exclude-standard"}));
        repository.files.insert(files.begin(), files.end());
        std::string edits = git_says(folder, {"status", "--porcelain=v2", "-z", "--untracked-files=no"});
        for (const std::string &name : deleted_in(edits))
            repository.files.erase(name);
        if (!edits.empty()) {
            edits.pop_back();
            repository.edits = sha256(edits);
        }
        repository.looked_at = true;
    } catch (const std::exception &problem) {
        repository.problem = problem.what();
    }
}

// Many of them at once, as most of the time is spent waiting for Git
void look_at_all(const Path &source, const Rules &rules, std::vector<Repository> &repositories)
{
    std::atomic<size_t> next = 0;
    std::vector<std::thread> workers;
    for (size_t i = 0; i < std::min(rules.workers, repositories.size()); ++i)
        workers.emplace_back([&] {
            for (size_t mine; (mine = next++) < repositories.size();)
                look_at(source, rules, repositories[mine]);
        });
    for (std::thread &worker : workers)
        worker.join();
}

// Android's "repo" tool keeps its manifests in a folder above the source.
std::optional<Path> repo_tool_folder(const Path &source)
{
    for (Path folder = source;; folder = folder.parent_path()) {
        if (is_folder(folder / ".repo"))
            return folder;
        if (folder == folder.parent_path())
            return std::nullopt;
    }
}

// The scan

struct Folder {
    long changed = 0;
    Words folders;
    std::string repository;                                                    // what kind, if it is one
    std::optional<Words> files;                                                // only needed outside of repositories
};

struct BuildFile {
    long size = 0, changed = 0;
    std::string sum;
    Words modules;
};

long changed_at(const struct stat &details)
{
    return details.st_mtim.tv_sec * 1000000000L + details.st_mtim.tv_nsec;
}

class Scan {
public:
    Scan(const Path &source, const Path &out) : source(source), kept(out / "discovery") {}

    Found start(bool again, const std::function<void()> &next)
    {
        if (!again)
            recall();
        walk_folders();
        if (next)
            next();
        look_at_all(source, rules, repositories);
        for (const Repository &repository : repositories)
            if (!repository.problem.empty())
                found.problems.push_back(repository.problem);
        sort_files();
        read_build_files();
        find_modules();
        write_down();
        return std::move(found);
    }

private:
    void recall()
    {
        const auto wrong = [&](const std::string &what) {
            return [this, what] { found.warnings.push_back(what); };
        };
        const auto cache = remembered(kept / "scan_cache.json", wrong("Discovery cache is corrupted; rebuilding it."));
        if (cache && member(*cache, "schema").number() != 1)
            found.warnings.push_back("Discovery cache is invalid; rebuilding it.");
        else if (cache)
            recall(*cache);
    }

    void recall(const Json &cache)
    {
        for (const auto &[name, entry] : member(cache, "dirs").members) {
            Folder &folder = folders[name];
            folder.changed = member(entry, "m").number();
            folder.folders = entry.words("d");
            folder.repository = entry.word("g");
            if (member(entry, "f").kind == Json::Kind::list)
                folder.files = entry.words("f");
        }
        for (const auto &[name, entry] : member(cache, "hashes").members) {
            if (entry.items.size() != 4)
                continue;
            BuildFile &file = known_files[name];
            file = {entry.items[0].number(), entry.items[1].number(), entry.items[2].text, {}};
            for (const Json &module : entry.items[3].items)
                file.modules.push_back(module.text);
        }
    }

    static bool read_folder(const Path &path, bool with_files, Folder &folder)
    {
        DIR *open = ::opendir(path.c_str());
        if (!open)
            return false;
        Words files;
        while (const dirent *entry = ::readdir(open)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..")
                continue;
            if (name == ".git")
                folder.repository = kind_of_repository(path);
            else if (entry->d_type == DT_UNKNOWN ? is_folder(path / name) && !is_link(path / name) : entry->d_type == DT_DIR)
                folder.folders.push_back(name);
            else
                files.push_back(name);
        }
        ::closedir(open);
        std::sort(folder.folders.begin(), folder.folders.end());
        if (with_files && folder.repository.empty()) {
            std::sort(files.begin(), files.end());
            folder.files = files;
        }
        return true;
    }

    void walk_folders()
    {
        std::map<std::string, Folder> seen;
        std::vector<std::pair<std::string, bool>> waiting = {{"", false}};
        while (!waiting.empty()) {
            auto [name, in_repository] = waiting.back();
            waiting.pop_back();
            const Path path = name.empty() ? source : source / name;
            struct stat details;
            if (::stat(path.c_str(), &details))
                continue;
            const auto known = folders.find(name);
            Folder folder;
            if (known != folders.end() && known->second.changed == changed_at(details)
                && (in_repository || known->second.files || !known->second.repository.empty())) {
                folder = known->second;
            } else {
                folder.changed = changed_at(details);
                if (!read_folder(path, !in_repository, folder))
                    continue;
            }
            const Folder &kept = seen[name] = std::move(folder);
            if (!kept.repository.empty()) {
                Repository repository;
                repository.path = name.empty() ? "." : name;
                repository.kind = kept.repository;
                repositories.push_back(repository);
                in_repository = true;
                if (rules.only_commit(name))
                    continue;
            }
            if (!in_repository && kept.files)
                for (const std::string &file : *kept.files)
                    if (const std::string whole = inside(name, file); !rules.ignores_file(whole))
                        files[no_repository].insert(whole);
            for (const std::string &each : kept.folders)
                if (const std::string whole = inside(name, each); !rules.ignores(whole))
                    waiting.emplace_back(whole, in_repository);
        }
        folders = std::move(seen);
        std::sort(repositories.begin(), repositories.end(), [](const Repository &one, const Repository &other) { return one.path < other.path; });
    }

    void sort_files()
    {
        std::set<std::string> paths;
        for (const Repository &repository : repositories)
            paths.insert(repository.path);
        for (Repository &repository : repositories) {
            if (!repository.looked_at)
                continue;
            std::set<std::string> &own = files[repository.path];
            for (const std::string &name : repository.files) {
                const std::string whole = repository.path == "." ? name : repository.path + '/' + name;
                if (!paths.count(whole) && !ends(name, "/") && !rules.ignores_file(whole))
                    own.insert(whole);
            }
        }
    }

    void read_build_files()
    {
        for (const auto &[owner, names] : files) {
            for (const std::string &name : names) {
                if (!rules.is_build_file(name))
                    continue;
                struct stat details;
                if (::stat((source / name).c_str(), &details)) {
                    found.problems.push_back(name + " is listed but missing from the source tree");
                    continue;
                }
                const auto known = known_files.find(name);
                if (known != known_files.end() && known->second.size == details.st_size && known->second.changed == changed_at(details)) {
                    build_files[name] = known->second;
                } else {
                    const std::string text = read(source / name);
                    build_files[name] = {details.st_size, changed_at(details), sha256(text), is_gn(name) ? modules_in(text, rules.marker) : Words()};
                }
                found.build_repositories.insert(owner);
            }
        }
    }

    static bool is_gn(const std::string &name) { return name_of(name) == "BUILD.gn"; }

    void find_modules()
    {
        for (const auto &[file, details] : build_files) {
            const std::string folder = folder_of(file);
            for (const std::string &name : details.modules) {
                const std::string label = "//" + folder + ':' + name;
                if (!found.modules.try_emplace(label, Module{name, file, folder}).second)
                    found.problems.push_back("Duplicate module registration: " + label + " in " + file);
                module_folders.insert(folder);
            }
        }
    }

    void write_down()
    {
        Json manifests = Json::object();
        const auto above = repo_tool_folder(source);
        if (above) {
            std::vector<Path> all = {*above / ".repo/manifest.xml"};
            for (const Path &file : files_like(*above / ".repo/manifests", "*.xml"))
                all.push_back(file);
            for (const Path &file : all)
                if (is_file(file))
                    manifests[path_below(file, *above)] = sha256_of_file(file);
        }
        Json sums = Json::object(), modules = Json::object(), contents = Json::object(), states = Json::object(), sources = Json::object();
        for (const auto &[name, details] : build_files)
            sums.members.emplace_back(name, details.sum);
        for (const auto &[label, module] : found.modules)
            modules.members.emplace_back(label, Json::object({{"file", module.file}, {"name", module.name}, {"path", module.folder}}));
        for (const auto &[owner, names] : files) {
            const Words all(names.begin(), names.end());
            sources.members.emplace_back(owner, all);
            contents.members.emplace_back(owner, Json::object({{"file_count", all.size()}, {"files_digest", sha256(join(all, std::string_view("\0", 1)))}}));
        }
        for (const Repository &each : repositories) {
            states.members.emplace_back(each.path, Json::object({{"kind", each.kind}, {"head", each.commit}, {"branch", each.branch},
                                                                 {"dirty_digest", each.edits}, {"scanned", each.looked_at}}));
            found.revisions[each.path] = each.commit + ' ' + each.branch;
        }
        std::string registry = "openwave_discovered_modules = [\n";
        for (const auto &[label, module] : found.modules)
            registry += "  \"" + label + "\",\n";
        registry += "]\n";
        found.modules_sum = sha256(registry);
        found.build_files_sum = sha256(text_of(sums));
        found.manifests_sum = sha256(text_of(manifests));

        const auto earlier = [&](const std::string &name) {
            return remembered(kept / name, [&] { found.warnings.push_back(name + " is corrupted; ignoring it."); });
        };
        report_modules(earlier("source_inventory.json"));
        report_repositories(earlier("repository_inventory.json"), states);
        report_files(earlier("source_files.json"));

        found.modules_changed = keep(kept / "module_registry.gni", registry);
        keep(kept / "source_inventory.json", text_of(Json::object({{"schema", 1}, {"build_files", sums}, {"manifests", manifests}, {"modules", modules},
                                                                   {"repositories", contents}})));
        keep(kept / "repository_inventory.json", text_of(Json::object({{"schema", 1}, {"repo_tool", above.has_value()}, {"repositories", states}})));
        keep(kept / "source_files.json", text_of(sources));
        keep(kept / "scan_cache.json", text_of(cache()));
    }

    Json cache() const
    {
        Json all = Json::object(), sums = Json::object();
        for (const auto &[name, folder] : folders)
            all.members.emplace_back(name, Json::object({{"m", folder.changed}, {"d", folder.folders},
                                                         {"g", folder.repository.empty() ? Json() : Json(folder.repository)},
                                                         {"f", folder.files ? Json(*folder.files) : Json()}}));
        for (const auto &[name, file] : build_files) {
            Json entry = Json::list();
            entry.items = {file.size, file.changed, file.sum, file.modules};
            sums.members.emplace_back(name, entry);
        }
        return Json::object({{"schema", 1}, {"dirs", all}, {"hashes", sums}});
    }

    void report_modules(const std::optional<Json> &earlier)
    {
        if (!earlier) {
            found.log.push_back("first scan: " + std::to_string(found.modules.size()) + " modules in " + std::to_string(build_files.size()) + " build files");
            return;
        }
        const Json &before = member(*earlier, "modules");
        std::set<std::string> now;
        for (const auto &[label, module] : found.modules)
            now.insert(label);
        std::set<std::string> added = without(now, names_of(before)), removed = without(names_of(before), now);
        Words moved;
        for (const std::string &label : std::set<std::string>(added)) {
            const auto from = std::find_if(removed.begin(), removed.end(), [&](const std::string &old) {
                return member(before, old).word("name") == found.modules.at(label).name;
            });
            if (from == removed.end())
                continue;
            moved.push_back(*from + " -> " + label);
            removed.erase(from);
            added.erase(label);
        }
        for (const std::string &label : added) {
            const std::string &folder = found.modules.at(label).folder;
            found.messages.push_back("Discovered new module: " + (folder.empty() ? label : folder));
            found.log.push_back("module added " + label);
        }
        for (const std::string &label : removed) {
            found.messages.push_back("Module removed: " + label);
            found.log.push_back("module removed " + label);
        }
        for (const std::string &change : moved) {
            found.messages.push_back("Module relocated: " + change);
            found.log.push_back("module moved " + change);
        }
    }

    void report_repositories(const std::optional<Json> &earlier, const Json &now)
    {
        if (!earlier)
            return;
        const Json &before = member(*earlier, "repositories");
        for (const std::string &path : without(names_of(now), names_of(before)))
            found.log.push_back("repository added " + path);
        for (const std::string &path : without(names_of(before), names_of(now)))
            found.log.push_back("repository removed " + path);
        for (const auto &[path, state] : now.members) {
            const Json *old = before.find(path);
            const auto version = [](const Json &each) { return each.word("head").substr(0, 12) + ' ' + each.word("branch"); };
            if (old && (old->word("head") != state.word("head") || old->word("branch") != state.word("branch")))
                found.log.push_back("repository revision changed " + path + ": " + version(*old) + " -> " + version(state));
        }
    }

    // The folder of the module that a file belongs to
    std::optional<std::string> module_of(const std::string &file) const
    {
        for (std::string folder = folder_of(file);; folder = folder_of(folder)) {
            if (module_folders.count(folder))
                return folder;
            if (folder.empty())
                return std::nullopt;
        }
    }

    bool is_named(const std::string &folder, const std::string &file) const
    {
        const Path build_file = source / folder / "BUILD.gn";
        return is_file(build_file) && has(read(build_file), '"' + file.substr(folder.empty() ? 0 : folder.size() + 1) + '"');
    }

    void report_files(const std::optional<Json> &earlier)
    {
        if (!earlier)
            return;
        for (const auto &[owner, list] : earlier->members) {
            const Words names = earlier->words(owner);
            const std::set<std::string> before(names.begin(), names.end()), &now = files[owner];
            for (const std::string &name : without(before, now)) {
                found.log.push_back("source removed " + name);
                if (const auto folder = module_of(name); folder && rules.is_source(name) && is_named(*folder, name))
                    found.problems.push_back("Source " + name + " was removed but " + *folder + "/BUILD.gn still lists it");
            }
            for (const std::string &name : without(now, before)) {
                found.log.push_back("source added " + name);
                if (const auto folder = module_of(name); folder && rules.is_source(name) && !rules.is_build_file(name) && !is_named(*folder, name))
                    found.warnings.push_back("New file " + name + " is not declared by " + *folder + "/BUILD.gn");
            }
        }
    }

    const Path source, kept;
    const Rules rules;
    std::map<std::string, Folder> folders;
    std::map<std::string, BuildFile> known_files, build_files;
    std::vector<Repository> repositories;
    std::map<std::string, std::set<std::string>> files;                        // by their repository
    std::set<std::string> module_folders;
    Found found;
};

} // namespace

Found scan_source(const Path &source, const Path &out, bool again, const std::function<void()> &next)
{
    return Scan(source, out).start(again, next);
}

Generated::Generated(const Path &out, const Path &source, const Path &build)
    : file(out / "discovery/discovery_state.json"), build(build), name(below(build, source) ? path_below(build, source) : build.string())
{
    if (auto earlier = remembered(file, [this] { broken = true; }))
        all = std::move(*earlier);
    if (!broken && all.kind == Json::Kind::object && (member(all, "schema").number() != 1 || member(all, "builds").kind != Json::Kind::object))
        broken = true;
    if (broken || all.kind != Json::Kind::object)
        all = Json::object({{"schema", 1}, {"builds", Json::object()}});
}

Json Generated::record_of(const Found &found) const
{
    Json revisions = Json::object();
    for (const std::string &path : found.build_repositories)
        if (const auto revision = found.revisions.find(path); revision != found.revisions.end())
            revisions[path] = revision->second;
    const Path settings = build / "args.gn";
    return Json::object({{"args_digest", is_file(settings) ? sha256_of_file(settings) : ""}, {"registry_digest", found.modules_sum},
                         {"build_files_digest", found.build_files_sum}, {"manifests_digest", found.manifests_sum}, {"revisions", revisions}});
}

Words Generated::reasons(const Found &found, bool anyway) const
{
    Words reasons;
    const bool there = is_file(build / "build.ninja");
    if (anyway)
        reasons.push_back("--force-gn requested");
    if (!there)
        reasons.push_back("build directory has not been generated");
    if (broken)
        reasons.push_back("discovery state was corrupted");
    const Json *before = member(all, "builds").find(name);
    if (!before) {
        if (there)
            reasons.push_back("no previous generation record");
        return reasons;
    }
    const Json now = record_of(found);
    const auto differs = [&](const char *part) { return before->word(part) != now.word(part); };
    if (differs("args_digest"))
        reasons.push_back("build arguments changed");
    if (found.modules_changed || differs("registry_digest"))
        reasons.push_back("module registry changed");
    if (differs("build_files_digest"))
        reasons.push_back("BUILD.gn or .gni files changed");
    if (differs("manifests_digest"))
        reasons.push_back("repository manifests changed");
    for (const auto &[path, revision] : member(now, "revisions").members)
        if (const Json *old = member(*before, "revisions").find(path); old && !(*old == revision))
            reasons.push_back("repository " + path + " changed revision or branch");
    return reasons;
}

void Generated::save(const Found &found)
{
    all["builds"][name] = record_of(found);
    keep(file, text_of(all));
}
