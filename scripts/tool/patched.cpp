// fetch-source and patch-source: third-party sources as the build wants them, in a folder of its own. The original stays as it is.
#include "base.h"
#include "digest.h"
#include "download.h"
#include "json.h"

#include <algorithm>
#include <cstdio>

#include <sys/stat.h>

int fetch_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool fetch-source --url URL --sha256 SUM --archive-dir FOLDER --destination FOLDER --stamp FILE\n"
                           "           [--strip NUMBER]\n"
                           "Downloads an archive and unpacks it, without the first folders of its paths (1 if nothing else is said).");
    const std::string url = options.needed("--url"), sum = options.needed("--sha256"), strip_count = options.value("--strip", "1");
    const Path archives = options.needed("--archive-dir"), folder = options.needed("--destination"), stamp = options.needed("--stamp");
    options.rest(0, 0);
    const Path archive = archives / Path(cut(url, "?").first).filename(), marker = folder / ".openwave-fetched";
    if (!is_file(marker) || strip(read(marker)) != sum) {
        if (!is_file(archive) || sha256_of_file(archive) != sum) {
            remove_file(archive);
            download(url, sum, archive);
        }
        remove_tree(folder);
        make_folders(folder);
        run({.words = {"tar", "--no-same-owner", "--no-same-permissions", "--strip-components=" + strip_count, "-xf", archive, "-C", folder}});
        write(marker, sum + '\n');
        say("fetched " + archive.filename().string());
    }
    write_if_changed(stamp, sum + '\n');
    return 0;
}

namespace {

// The entries of the source's top folder. INCLUDE, if there is one, names the folders that are wanted.
Words chosen_entries(const Path &source, const Words &include)
{
    Words names = names_in(source);
    std::erase_if(names, [&](const std::string &name) {
        return name == ".git" || (!include.empty() && is_folder(source / name) && !is_link(source / name) && !one_of(name, include));
    });
    std::sort(names.begin(), names.end());
    return names;
}

// Changes with the patches, and with the size or time of any file of the source
std::string fingerprint(const Path &source, const Words &entries, const Words &patches, const std::string &strip, Words include,
                        const std::string &autoreconf)
{
    std::sort(include.begin(), include.end());
    include.erase(std::unique(include.begin(), include.end()), include.end());
    Digest sum;
    sum.add(strip + Json(include).dump(0) + (autoreconf.empty() ? "" : "autoreconf " + autoreconf));
    for (const std::string &patch : patches)
        sum.add(sha256_of_file(patch));
    const auto add = [&](const Path &path) {
        const struct stat about = information(path);
        sum.add(path.string() + '\0' + std::to_string(about.st_size) + '\0' + std::to_string(about.st_mtim.tv_sec) + '\0');
    };
    for (const std::string &name : entries) {
        if (is_link(source / name) || !is_folder(source / name)) {
            add(source / name);
            continue;
        }
        walk(source / name, false, [&](const Path &folder, Words &folders, Words &files) {
            std::erase(folders, ".git");
            std::sort(folders.begin(), folders.end());
            std::sort(files.begin(), files.end());
            for (const std::string &file : files)
                add(folder / file);
        });
    }
    return sum.finish();
}

} // namespace

int patch_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool patch-source --source FOLDER --destination FOLDER --stamp FILE [--patch FILE]...\n"
                           "           [--include FOLDER]... [--strip NUMBER] [--autoreconf FOLDER]\n"
                           "Copies a source, or its top files and the included folders, and patches the copy.");
    const Path source = tidy(options.needed("--source")), folder = options.needed("--destination"), stamp = options.needed("--stamp");
    const Words patches = options.values("--patch"), include = options.values("--include");
    const std::string strip_count = options.value("--strip", "1"), autoreconf = options.value("--autoreconf");
    options.rest(0, 0);
    const Words entries = chosen_entries(source, include);
    const std::string wanted = fingerprint(source, entries, patches, strip_count, include, autoreconf);
    const Path marker = folder / ".openwave-patched";
    if (is_file(marker) && strip(read(marker)) == wanted) {
        write_if_changed(stamp, wanted + '\n');
        return 0;
    }
    remove_tree(folder);
    make_folders(folder);
    for (const std::string &name : entries) {
        if (is_link(source / name))
            make_link(link_target(source / name), folder / name);
        else if (is_folder(source / name))
            copy_tree(source / name, folder / name, true, ".git");
        else
            copy_over(source / name, folder / name);
    }
    const auto patched = [&](const std::string &patch, const Words &more) {
        Words all = {"patch", "-p" + strip_count, "-d", folder, "--no-backup-if-mismatch", "-s"};
        all.insert(all.end(), more.begin(), more.end());
        all.insert(all.end(), {"-i", patch});
        return ask({.words = all});
    };
    const auto check = [](const Said &said, const std::string &problem) {
        if (!said.code)
            return;
        std::fputs((said.output + said.errors).c_str(), stderr);
        fail(problem);
    };
    // The source may have some of the patches already. Those come off first, so that all go on in their order.
    for (auto patch = patches.rbegin(); patch != patches.rend(); ++patch)
        if (patched(*patch, {"-R", "--dry-run"}).code == 0)
            check(patched(*patch, {"-R"}), "could not undo already applied patch: " + *patch);
    for (const std::string &patch : patches)
        check(patched(patch, {}), "patch failed: " + patch);
    if (!autoreconf.empty())
        check(ask({.words = {"autoreconf", "-fi", autoreconf}, .folder = folder}), "autoreconf failed in " + (folder / autoreconf).string());
    write(marker, wanted + '\n');
    write_if_changed(stamp, wanted + '\n');
    say("patched " + std::to_string(patches.size()) + " patch(es) into " + folder.filename().string());
    return 0;
}
