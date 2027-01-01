// From a prepared tree to the disk images: what goes on which disk, who owns it, and the SELinux labels
#include "base.h"
#include "selinux.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <set>

#include <dlfcn.h>
#include <unistd.h>

// split-rootfs: a tree for the system disk and one for the user's disk, which is mounted at /Data

namespace {

const Words data_folders = {"Data", "Applications", "var", "opt"};       // the system disk only keeps them as empty folders

void same_folder(const Path &from, const Path &to)
{
    if (::mkdir(to.c_str(), 0755) < 0)
        fail("Cannot make " + to.string() + ": " + std::strerror(errno));
    copy_details(from, to);
}

Words sorted_names(const Path &folder)
{
    Words names = names_in(folder);
    std::sort(names.begin(), names.end());
    return names;
}

// The system's files are hard links, so that no second copy of them has to be written. The user's few files are copied.
void same_entry(const Path &from, const Path &to, bool copy)
{
    const mode_t mode = information(from).st_mode;
    if (S_ISDIR(mode)) {
        same_folder(from, to);
        for (const std::string &name : sorted_names(from))
            same_entry(from / name, to / name, copy);
    } else if (S_ISLNK(mode)) {
        make_link(link_target(from), to);
    } else if (!S_ISREG(mode)) {
        fail("Unsupported file type in rootfs: " + from.string());
    } else if (copy || ::link(from.c_str(), to.c_str()) < 0) {
        if (!copy && errno != EXDEV)
            fail("Cannot link " + to.string() + ": " + std::strerror(errno));
        copy_over(from, to);
    }
}

void make_folder(const Path &path)
{
    if (present(path))
        return;
    make_folders(path);
    set_mode(path, 0755);
}

} // namespace

void split_tree(const Path &tree, const Path &system, const Path &data)
{
    same_folder(tree, system);
    for (const std::string &name : sorted_names(tree)) {
        if (!one_of(name, data_folders)) {
            same_entry(tree / name, system / name, false);
            continue;
        }
        if (is_link(tree / name) || !is_folder(tree / name))
            fail("/" + name + " must be a directory in the rootfs");
        same_folder(tree / name, system / name);
    }
    for (const char *path : {"usr", "usr/local", "usr/local/lib", "usr/local/lib/systemd", "usr/local/lib/systemd/system"})
        make_folder(system / path);

    same_entry(tree / "Data", data, true);
    make_folder(data / "SystemData");
    same_entry(tree / "Applications", data / "Applications", true);
    same_entry(tree / "var", data / "SystemData/var", true);
    same_entry(tree / "opt", data / "SystemData/opt", true);
    make_folder(data / "Services");
    make_folder(data / "Services/system");
}

int split_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool split-rootfs TREE SYSTEM-TREE DATA-TREE\n"
                           "Splits a prepared tree into what the system disk holds and what the user's disk holds. TREE stays as it is.\n"
                           "The user's disk is mounted at /Data: its Applications, SystemData/var and SystemData/opt appear as\n"
                           "/Applications, /var and /opt, Services/system has services that somebody added, and Users the home folders.");
    const Words paths = options.rest(3, 3);
    if (is_link(paths[0]))
        fail("Refusing symlinked rootfs: " + paths[0]);
    const Path tree = existing(paths[0]);
    if (!is_folder(tree))
        fail("Not a directory: " + tree.string());
    for (const Path path : {paths[1], paths[2]}) {
        if (present(path))
            fail("Refusing to reuse an existing path: " + path.string());
        make_folders(fs::absolute(path).parent_path());
    }
    split_tree(tree, paths[1], paths[2]);
    say("Split done: system files in " + paths[1] + ", user data in " + paths[2]);
    return 0;
}

// image-owners: who owns the files, while fakeroot remembers it for the image

namespace {

using Owner = std::pair<uid_t, gid_t>;

Path without_links(const Path &tree, const std::string &path)
{
    Path current = tree;
    for (const std::string &part : split(path, '/')) {
        current /= part;
        if (is_link(current))
            fail("Unsafe symlink in ownership path: " + current.string());
        if (!present(current))
            break;
    }
    return tree / path;
}

std::map<std::string, Owner> users_of(const Path &tree, const Path &database)
{
    without_links(tree, "etc");
    Path passwd = tree / "etc/passwd";
    if (is_link(passwd)) {
        if (link_target(passwd) != "../var/lib/openwave-accounts/passwd")
            fail("etc/passwd is not the symlink it should be");
        if (database.empty())
            passwd = without_links(tree, "var/lib/openwave-accounts/passwd");
    }
    if (!database.empty())
        passwd = database;
    if (is_link(passwd) || !is_file(passwd))
        fail("Missing rootfs/etc/passwd");
    std::map<std::string, Owner> users;
    for (const std::string &line : lines(read(passwd))) {
        const Words parts = split(line, ':');
        if (parts.size() >= 7 && is_number(parts[2]) && is_number(parts[3]) && !parts[0].empty() && !is_number(parts[0].substr(0, 1))
            && parts[0].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") == std::string::npos)
            users[parts[0]] = {uid_t(std::stoul(parts[2])), gid_t(std::stoul(parts[3]))};
    }
    return users;
}

void own(const Path &path, Owner owner)
{
    if (::lchown(path.c_str(), owner.first, owner.second) < 0)
        fail("Cannot change the owner of " + path.string() + ": " + std::strerror(errno));
}

void own_everything(const Path &folder, Owner owner, const std::string &shown)
{
    if (is_link(folder) || !is_folder(folder))
        fail("Not a directory: " + folder.string());
    own(folder, owner);
    for (const Path &path : everything_in(folder))
        own(path, owner);
    say("Image owner /" + shown + ": " + std::to_string(owner.first) + ":" + std::to_string(owner.second));
}

} // namespace

int owners_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool image-owners TREE [--data-tree FOLDER --accounts PASSWD]\n"
                           "Sets the file owners for an image. Only for use inside fakeroot, while the image is being filled.");
    Path data = options.value("--data-tree"), database = options.value("--accounts");
    const Path tree = existing(options.rest(1, 1)[0]);
    if (variable("FAKEROOTKEY").empty())
        fail("Requires fakeroot; refusing to change host ownership");
    if (data.empty() != database.empty())
        options.refuse("--data-tree and --accounts go together");
    if (!is_folder(tree))
        fail("TREE must be a directory");
    if (!data.empty()) {
        if (is_link(data) || !is_folder(data))
            fail("--data-tree must be a directory");
        data = existing(data);
        database = existing(database);
    }
    const auto users = users_of(tree, database);
    // What belongs to whoever builds the image here belongs to root on the phone. Other owners stay as they are.
    const std::string user = variable("OPENWAVE_IMAGE_BUILDER_UID"), group = variable("OPENWAVE_IMAGE_BUILDER_GID");
    if (!is_number(user) || !is_number(group))
        fail("Pass the real builder UID/GID captured before entering fakeroot");
    for (const Path &top : {tree, data}) {
        if (top.empty())
            continue;
        std::vector<Path> paths = everything_in(top);
        paths.push_back(top);
        for (const Path &path : paths) {
            const struct stat about = information(path);
            const Owner owner = {about.st_uid == std::stoul(user) ? 0 : about.st_uid, about.st_gid == std::stoul(group) ? 0 : about.st_gid};
            if (owner != Owner{about.st_uid, about.st_gid})
                own(path, owner);
        }
    }
    const Path homes = data.empty() ? without_links(tree, "Data/Users") : without_links(data, "Users");
    if (present(homes)) {
        if (!is_folder(homes))
            fail("Data/Users is not a directory");
        for (const std::string &name : sorted_names(homes)) {
            if (is_link(homes / name) || !is_folder(homes / name))
                fail("Unexpected user home entry: " + (homes / name).string());
            if (!users.count(name))
                fail("No account for /Data/Users/" + name);
            own_everything(homes / name, users.at(name), "Data/Users/" + name);
        }
    }
    const std::string session = "run/user/1000";
    if (users.count("ocean") && present(without_links(tree, session))) {
        if (users.at("ocean").first != 1000)
            fail(session + " requires ocean UID 1000");
        own_everything(tree / session, users.at("ocean"), session);
    }
    say("File owners set for the image");
    return 0;
}

// label-ext4: the SELinux label of every file, written into a copy of an image that is never mounted

namespace {

void check(bool right, const std::string &problem)
{
    if (!right)
        fail(problem);
}

// This computer's libselinux, without needing its development files
class Labels {
public:
    explicit Labels(const Path &file)
    {
        const std::string name = file.filename();
        for (const Path &other : files_like(file.parent_path(), name + "*"))
            check(other.filename() == name, "Unsupported file_contexts companions: " + other.filename().string());
        library = ::dlopen("libselinux.so.1", RTLD_NOW);
        check(library, "Host libselinux.so.1 is required");
        const auto open = find<void *(unsigned, const Option *, unsigned)>("selabel_open");
        lookup = find<int(void *, char **, const char *, int)>("selabel_lookup_raw");
        release = find<void(char *)>("freecon");
        close = find<void(void *)>("selabel_close");
        const Option option = {3, file.c_str()};          // SELABEL_OPT_PATH
        errno = 0;
        handle = open(0, &option, 1);                     // SELABEL_CTX_FILE
        check(handle, "Cannot load file contexts: " + file.string() + ": " + std::strerror(errno));
    }
    ~Labels() { close(handle); }

    std::string of(const std::string &path, mode_t mode) const
    {
        char *found = nullptr;
        errno = 0;
        if (lookup(handle, &found, path.c_str(), int(mode)) != 0)
            fail("No SELinux file-context match for '" + path + "' (mode " + octal(mode) + "): " + std::strerror(errno ? errno : EINVAL));
        const std::string label = found;
        release(found);
        check(starts(label, "system_u:object_r:") && has(label, ":s0"), "Unexpected SELinux context for " + path + ": " + label);
        return label;
    }

private:
    struct Option {
        int type;
        const char *value;
    };
    template <typename Function>
    Function *find(const char *name)
    {
        void *const symbol = ::dlsym(library, name);
        check(symbol, std::string("Host libselinux.so.1 has no ") + name);
        return reinterpret_cast<Function *>(symbol);
    }
    void *library = nullptr, *handle = nullptr;
    int (*lookup)(void *, char **, const char *, int) = nullptr;
    void (*release)(char *) = nullptr;
    void (*close)(void *) = nullptr;
};

// Every file with its path in the image, in the order in which debugfs gets them
std::vector<std::pair<std::string, mode_t>> files_to_label(const Path &tree)
{
    std::vector<std::pair<std::string, mode_t>> found, waiting = {{"/", information(tree).st_mode}};
    while (!waiting.empty()) {
        const auto folder = waiting.back();
        waiting.pop_back();
        found.push_back(folder);
        Words names = sorted_names(tree / folder.first.substr(1));
        std::reverse(names.begin(), names.end());
        for (const std::string &name : names) {
            const std::string path = (folder.first == "/" ? "" : folder.first) + "/" + name;
            const mode_t mode = information(tree / path.substr(1)).st_mode;
            (S_ISDIR(mode) ? waiting : found).emplace_back(path, mode);
        }
    }
    if (!present(tree / "lost+found"))                    // mke2fs adds it
        found.emplace_back("/lost+found", S_IFDIR | 0700);
    return found;
}

std::string for_debugfs(const std::string &path)
{
    check(std::none_of(path.begin(), path.end(), [](unsigned char letter) { return letter < 32 || letter == 127; }),
          "Unsafe path in debugfs command: " + path);
    return '"' + replace(path, "\"", "\"\"") + '"';
}

void check_image(const Path &image, const std::string &problem)
{
    const Said said = ask({.words = {"e2fsck", "-fn", image}});
    check(said.code == 0, problem + ":\n" + said.output + said.errors);
}

} // namespace

int label_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool label-ext4 --rootfs TREE --image IMAGE --output NEW-IMAGE\n"
                           "           [--contexts-root TREE --guest-prefix PATH [--alias PATH-IN-TREE=PATH-ON-PHONE]...]\n"
                           "Copies an ext4 image of TREE and labels every file in the copy with the SELinux policy in TREE. For a disk\n"
                           "without a policy, --contexts-root names the tree that has it, and --guest-prefix where the disk is mounted.");
    const Path tree = existing(options.needed("--rootfs")), image = existing(options.needed("--image"));
    const Path output = fs::absolute(options.needed("--output"));
    const std::string other = options.value("--contexts-root"), prefix = options.value("--guest-prefix");
    std::vector<std::pair<std::string, std::string>> aliases;
    for (const std::string &alias : options.values("--alias")) {
        const auto [from, to] = cut(alias, "=");
        if (!starts(from, "/") || !starts(to, "/"))
            options.refuse("Bad --alias: " + alias);
        aliases.emplace_back(from, to);
    }
    options.rest(0, 0);
    if (other.empty() != prefix.empty() || (prefix.empty() && !aliases.empty()))
        options.refuse("--contexts-root and --guest-prefix go together, and --alias needs them");
    std::stable_sort(aliases.begin(), aliases.end(), [](const auto &one, const auto &two) { return one.first.size() > two.first.size(); });
    check(is_folder(tree), "Not a directory: " + tree.string());
    check(is_file(image), "Not a regular image: " + image.string());
    check(!present(output), "Refusing to overwrite an existing destination: " + output.string());
    const Path policies = other.empty() ? tree : existing(other);
    const std::string contexts = "etc/selinux/openwave/contexts/files/file_contexts";
    for (const std::string &file : {contexts, policy_file()})
        check(is_file(policies / file) && fs::file_size(policies / file) > 0, "Missing " + (policies / file).string());
    for (const char *program : {"debugfs", "e2fsck", "cp"})
        check(find_program(program).has_value(), std::string("Missing host utility: ") + program);

    TemporaryFolder temporary("openwave-label-");
    const Path commands = temporary.path / "commands.txt";
    say("Checking source image (read-only)...");
    check_image(image, "Source image failed read-only e2fsck");
    if (other.empty())
        for (const std::string &file : {policy_file(), contexts}) {
            const Path copy = temporary.path / Path(file).filename();
            ask({.words = {"debugfs", "-R", "dump " + for_debugfs("/" + file) + " " + for_debugfs(copy), image}});
            check(is_file(copy) && read(copy) == read(tree / file), "Image and staging disagree: /" + file);
        }

    const Labels labels(policies / contexts);
    std::map<std::string, Path> values;
    std::map<std::pair<dev_t, ino_t>, std::string> linked;
    std::string change, ask_again, expected;
    const auto files = files_to_label(tree);
    for (const auto &[path, mode] : files) {
        check(!S_ISSOCK(mode), "Cannot label socket in staging tree: " + path);
        // The rules are about the place where the phone shows a file.
        std::string place = prefix.empty() ? path : path == "/" ? prefix : strip(prefix, "/").insert(0, "/") + path;
        for (const auto &[from, to] : aliases)
            if (path == from || starts(path, from + "/")) {
                place = to + path.substr(from.size());
                break;
            }
        const std::string label = labels.of(place, mode);
        if (present(tree / path.substr(1))) {
            const struct stat about = information(tree / path.substr(1));
            const auto known = linked.emplace(std::pair{about.st_dev, about.st_ino}, label).first;
            check(known->second == label, "Conflicting labels for hard-linked inode: " + path);
        }
        if (!values.count(label)) {
            values[label] = temporary.path / ("label-" + std::to_string(values.size()));
            write(values[label], label + '\0');
        }
        change += "ea_set -f " + for_debugfs(values[label]) + " " + for_debugfs(path) + " security.selinux\n";
        ask_again += "ea_get " + for_debugfs(path) + " security.selinux\n";
        expected += label + "\\000\n";
    }
    say("Prepared " + std::to_string(files.size()) + " labels, " + std::to_string(values.size()) + " different ones");
    make_folders(output.parent_path());
    say("Copying ext4 image without modifying the original...");
    run({.words = {"cp", "--reflink=auto", "--sparse=always", "--", image, output}});
    say("Labeling the files in the copy...");
    write(commands, change);
    const Path log = output.string() + ".label.log";
    const int code = status({.words = {"debugfs", "-w", "-f", commands, output}, .output = log, .both = true});
    check(code == 0, "debugfs failed; examine " + log.string());
    // debugfs reports success even if one of the commands failed, so its messages are searched, and every label is read back.
    Words problems;
    for (const std::string &line : lines(read(log)))
        for (const char *problem : {"while setting extended attribute", "File not found by ext2_lookup", "No such file or directory",
                                    "Invalid argument", "Bad inode number", "does not exist", "Filesystem is read-only"})
            if (has(line, problem)) {
                problems.push_back(line);
                break;
            }
    check(problems.empty(), "Some debugfs commands failed (" + std::to_string(problems.size()) + "):\n"
              + join(Words(problems.begin(), problems.begin() + std::min<ptrdiff_t>(12, problems.size())), "\n") + "\nComplete log: " + log.string());
    write(commands, ask_again);
    std::string found;
    for (const std::string &line : lines(answer({.words = {"debugfs", "-f", commands, output}})))
        if (starts(line, "security.selinux (") && ends(line, "\""))
            found += line.substr(line.find('"') + 1, line.size() - line.find('"') - 2) + "\n";
    check(found == expected, "Full inode-label readback failed");
    say("Checking labeled image (read-only)...");
    check_image(output, "Labeled image failed e2fsck");
    say("SUCCESS: " + output.string());
    say("SELinux attributes processed: " + std::to_string(files.size()) + "; debugfs log: " + log.string());
    return 0;
}
