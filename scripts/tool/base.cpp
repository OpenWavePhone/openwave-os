#include "base.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

void fail(const std::string &message)
{
    throw Failure(message);
}

namespace {

[[noreturn]] void broken(const Path &path)
{
    throw Failure(path.string() + ": " + std::strerror(errno));
}

struct File {
    explicit File(int number) : number(number) {}
    ~File()
    {
        if (number >= 0)
            close(number);
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    int number;
};

void write_all(int file, std::string_view text, const Path &path)
{
    while (!text.empty()) {
        const ssize_t count = ::write(file, text.data(), text.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            broken(path);
        text.remove_prefix(size_t(count));
    }
}

bool type_is(const Path &path, mode_t type)
{
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFMT) == type;
}

} // namespace

const Path &root()
{
    static const Path folder = variable("OPENWAVE_TOOL_ROOT", TOOL_ROOT);
    return folder;
}

std::string variable(const char *name, const std::string &otherwise)
{
    const char *value = std::getenv(name);
    return value && *value ? value : otherwise;
}

std::string target()
{
    return variable("OPENWAVE_TARGET_TRIPLE", default_target);
}

// Text

void say(const std::string &line)
{
    std::fputs((line + '\n').c_str(), stdout);
    std::fflush(stdout);
}

bool starts(std::string_view text, std::string_view with)
{
    return text.substr(0, with.size()) == with;
}

bool ends(std::string_view text, std::string_view with)
{
    return text.size() >= with.size() && text.substr(text.size() - with.size()) == with;
}

bool has(std::string_view text, std::string_view part)
{
    return text.find(part) != text.npos;
}

bool one_of(std::string_view text, const Words &list)
{
    return std::find(list.begin(), list.end(), text) != list.end();
}

std::string strip(std::string_view text, std::string_view characters)
{
    const size_t first = text.find_first_not_of(characters);
    if (first == text.npos)
        return {};
    return std::string(text.substr(first, text.find_last_not_of(characters) - first + 1));
}

std::string replace(std::string text, std::string_view before, std::string_view after)
{
    for (size_t at = 0; !before.empty() && (at = text.find(before, at)) != text.npos; at += after.size())
        text.replace(at, before.size(), after);
    return text;
}

std::string join(const Words &words, std::string_view between)
{
    std::string text;
    for (size_t i = 0; i < words.size(); ++i)
        text.append(i ? between : "").append(words[i]);
    return text;
}

Words split(std::string_view text, char at)
{
    Words parts;
    for (size_t end; (end = text.find(at)) != text.npos; text.remove_prefix(end + 1))
        parts.emplace_back(text.substr(0, end));
    parts.emplace_back(text);
    return parts;
}

Words fields(std::string_view text)
{
    Words parts;
    for (size_t first; (first = text.find_first_not_of(" \t\r\n\v\f")) != text.npos;) {
        text.remove_prefix(first);
        const size_t end = std::min(text.find_first_of(" \t\r\n\v\f"), text.size());
        parts.emplace_back(text.substr(0, end));
        text.remove_prefix(end);
    }
    return parts;
}

Words lines(std::string_view text)
{
    Words parts = split(text, '\n');
    if (parts.back().empty())
        parts.pop_back();
    for (std::string &part : parts)
        if (!part.empty() && part.back() == '\r')
            part.pop_back();
    return parts;
}

std::pair<std::string, std::string> cut(const std::string &text, std::string_view at)
{
    const size_t end = text.find(at);
    return end == text.npos ? std::pair{text, std::string()} : std::pair{text.substr(0, end), text.substr(end + at.size())};
}

bool is_number(std::string_view text)
{
    return !text.empty() && text.find_first_not_of("0123456789") == text.npos;
}

std::string octal(unsigned number)
{
    char text[16];
    std::snprintf(text, sizeof text, "%o", number);
    return text;
}

std::string random_name()
{
    std::random_device source;
    std::string name;
    for (int i = 0; i < 4; ++i) {
        char text[9];
        std::snprintf(text, sizeof text, "%08x", source());
        name += text;
    }
    return name;
}

// Files

bool present(const Path &path)
{
    struct stat info;
    return ::lstat(path.c_str(), &info) == 0;
}

bool is_link(const Path &path)
{
    struct stat info;
    return ::lstat(path.c_str(), &info) == 0 && S_ISLNK(info.st_mode);
}

bool is_file(const Path &path)
{
    return type_is(path, S_IFREG);
}

bool is_folder(const Path &path)
{
    return type_is(path, S_IFDIR);
}

bool may_run(const Path &path)
{
    return ::access(path.c_str(), X_OK) == 0;
}

std::string link_target(const Path &path)
{
    std::string text(4096, '\0');
    const ssize_t length = ::readlink(path.c_str(), text.data(), text.size());
    if (length < 0)
        broken(path);
    text.resize(size_t(length));
    return text;
}

struct stat information(const Path &path)
{
    struct stat info;
    if (::lstat(path.c_str(), &info))
        broken(path);
    return info;
}

std::string read(const Path &path)
{
    return beginning(path, std::string::npos);
}

std::string beginning(const Path &path, size_t length)
{
    const File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (file.number < 0)
        broken(path);
    std::string text;
    std::vector<char> part(std::min<size_t>(length, 1 << 20));
    while (text.size() < length) {
        const ssize_t count = ::read(file.number, part.data(), std::min(part.size(), length - text.size()));
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            broken(path);
        if (!count)
            break;
        text.append(part.data(), size_t(count));
    }
    return text;
}

void write(const Path &path, std::string_view text)
{
    const File file(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666));
    if (file.number < 0)
        broken(path);
    write_all(file.number, text, path);
}

bool write_if_changed(const Path &path, const std::string &text)
{
    if (is_file(path) && read(path) == text)
        return false;
    make_folders(path.parent_path());
    const Path fresh = path.string() + ".tmp";
    write(fresh, text);
    fs::rename(fresh, path);
    return true;
}

mode_t mode_of(const Path &path)
{
    struct stat info;
    if (::stat(path.c_str(), &info))
        broken(path);
    return info.st_mode & 07777;
}

void set_mode(const Path &path, mode_t mode)
{
    if (::chmod(path.c_str(), mode))
        broken(path);
}

void make_folders(const Path &path)
{
    if (is_folder(path) || path.empty())
        return;
    make_folders(path.parent_path());
    if (::mkdir(path.c_str(), 0777) && !(errno == EEXIST && is_folder(path)))
        broken(path);
}

void make_link(const std::string &to, const Path &path)
{
    if (::symlink(to.c_str(), path.c_str()))
        broken(path);
}

void remove_file(const Path &path)
{
    if (::unlink(path.c_str()) && errno != ENOENT)
        broken(path);
}

void remove_tree(const Path &path)
{
    fs::remove_all(path);
}

void copy_details(const Path &from, const Path &to)
{
    struct stat info;
    if (::stat(from.c_str(), &info))
        broken(from);
    const struct timespec times[2] = {info.st_atim, info.st_mtim};
    if (::chmod(to.c_str(), info.st_mode & 07777) || ::utimensat(AT_FDCWD, to.c_str(), times, 0))
        broken(to);
}

void copy_over(const Path &from, const Path &to)
{
    const File source(::open(from.c_str(), O_RDONLY | O_CLOEXEC));
    struct stat info;
    if (source.number < 0 || ::fstat(source.number, &info))
        broken(from);
    if (!S_ISREG(info.st_mode))
        fail(from.string() + " is not a regular file");
    const File copy(::open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666));
    if (copy.number < 0)
        broken(to);
    ssize_t count = 0;
    while ((count = ::copy_file_range(source.number, nullptr, copy.number, nullptr, size_t(1) << 30, 0)) > 0) {
    }
    if (count < 0) { // not every pair of file systems can do that
        if (::lseek(source.number, 0, SEEK_SET) || ::ftruncate(copy.number, 0) || ::lseek(copy.number, 0, SEEK_SET))
            broken(to);
        std::vector<char> part(1 << 20);
        while ((count = ::read(source.number, part.data(), part.size())) > 0)
            write_all(copy.number, {part.data(), size_t(count)}, to);
        if (count < 0)
            broken(from);
    }
    const struct timespec times[2] = {info.st_atim, info.st_mtim};
    if (::fchmod(copy.number, info.st_mode & 07777) || ::futimens(copy.number, times))
        broken(to);
}

void copy_tree(const Path &from, const Path &to, bool keep_links, const std::string &left_out)
{
    make_folders(to);
    for (const std::string &name : names_in(from)) {
        if (name == left_out)
            continue;
        const Path source = from / name, copy = to / name;
        if (keep_links && is_link(source)) {
            remove_file(copy);
            make_link(link_target(source), copy);
            const struct stat about = information(source);
            const struct timespec times[2] = {about.st_atim, about.st_mtim};
            if (::utimensat(AT_FDCWD, copy.c_str(), times, AT_SYMLINK_NOFOLLOW))
                broken(copy);
        } else if (is_folder(source)) {
            copy_tree(source, copy, keep_links, left_out);
        } else {
            copy_over(source, copy);
        }
    }
    copy_details(from, to);
}

void move(const Path &from, const Path &to)
{
    if (::rename(from.c_str(), to.c_str()) == 0)
        return;
    if (errno != EXDEV)
        broken(from);
    run({.words = {"mv", "--", from, to}});
}

Path real(const Path &path)
{
    const Path found = fs::weakly_canonical(fs::absolute(path));
    return found.has_filename() ? found : found.parent_path();
}

Path existing(const Path &path)
{
    std::error_code problem;
    const Path found = fs::canonical(path, problem);
    if (problem)
        fail(path.string() + ": " + problem.message());
    return found;
}

bool below(const Path &path, const Path &folder)
{
    return std::mismatch(folder.begin(), folder.end(), path.begin(), path.end()).first == folder.end();
}

std::string path_below(const Path &path, const Path &to)
{
    return path.lexically_relative(to).generic_string();
}

std::string tidy(const std::string &path)
{
    std::string text = starts(path, "/") ? "/" : "";
    for (const std::string &part : split(path, '/'))
        if (!part.empty() && part != ".")
            text += part + '/';
    if (text.size() > 1)
        text.pop_back();
    return text.empty() ? "." : text;
}

void write_depfile(const Path &file, const std::string &target, const Words &inputs)
{
    std::string text = target + ':';
    for (const std::string &input : inputs) {
        if (input.find_first_of("^\n\r\t") != input.npos) // Ninja can't read these
            continue;
        text += ' ';
        for (const char c : input) {
            if (c == ' ' || c == '#')
                text += '\\';
            text += c;
            if (c == '$')
                text += c;
        }
    }
    write_if_changed(file, text + '\n');
}

Words names_in(const Path &folder)
{
    const std::unique_ptr<DIR, int (*)(DIR *)> list(::opendir(folder.c_str()), ::closedir);
    if (!list)
        broken(folder);
    Words names;
    while (const dirent *entry = ::readdir(list.get()))
        if (std::strcmp(entry->d_name, ".") && std::strcmp(entry->d_name, ".."))
            names.emplace_back(entry->d_name);
    return names;
}

std::vector<Path> files_like(const Path &folder, const std::string &pattern)
{
    std::vector<Path> found;
    if (is_folder(folder))
        for (const std::string &name : names_in(folder))
            if (::fnmatch(pattern.c_str(), name.c_str(), 0) == 0)
                found.push_back(folder / name);
    std::sort(found.begin(), found.end());
    return found;
}

std::vector<Path> everything_in(const Path &folder)
{
    std::vector<Path> found;
    if (!is_folder(folder))
        return found;
    walk(folder, false, [&](const Path &each, Words &folders, Words &files) {
        for (const Words *names : {&folders, &files})
            for (const std::string &name : *names)
                found.push_back(each / name);
    });
    return found;
}

void walk(const Path &top, bool through_links, const std::function<void(const Path &, Words &, Words &)> &visit)
{
    Words folders, files;
    for (const std::string &name : names_in(top))
        (is_folder(top / name) ? folders : files).push_back(name);
    visit(top, folders, files);
    for (const std::string &name : folders)
        if (through_links || !is_link(top / name))
            walk(top / name, through_links, visit);
}

namespace {

Path fresh_folder(const std::string &prefix, const Path &in)
{
    std::string name = (in.empty() ? fs::temp_directory_path() : in) / (prefix + "XXXXXX");
    if (!::mkdtemp(name.data()))
        broken(name);
    return name;
}

} // namespace

TemporaryFolder::TemporaryFolder(const std::string &prefix, const Path &in) : path(fresh_folder(prefix, in)) {}

TemporaryFolder::~TemporaryFolder()
{
    std::error_code ignored;
    fs::remove_all(path, ignored);
}

// Other programs

namespace {

struct rlimit usual_memory = {RLIM_INFINITY, RLIM_INFINITY};

[[noreturn]] void become(const Command &command)
{
    ::setrlimit(RLIMIT_AS, &usual_memory);
    if (command.only_with)
        ::clearenv();
    for (const std::string &name : command.without)
        ::unsetenv(name.c_str());
    for (const auto &[name, value] : command.with)
        ::setenv(name.c_str(), value.c_str(), 1);
    std::vector<char *> words;
    for (const std::string &word : command.words)
        words.push_back(const_cast<char *>(word.c_str()));
    words.push_back(nullptr);
    if (command.folder.empty() || ::chdir(command.folder.c_str()) == 0)
        ::execvp(words[0], words.data());
    std::fprintf(stderr, "%s: %s\n", words[0], std::strerror(errno));
    ::_exit(127);
}

int code_of(int result)
{
    return WIFEXITED(result) ? WEXITSTATUS(result) : 128 + WTERMSIG(result);
}

int finished(pid_t child)
{
    int result = 0;
    while (::waitpid(child, &result, 0) < 0 && errno == EINTR) {
    }
    return code_of(result);
}

pid_t begin()
{
    std::fflush(stdout);
    const pid_t child = ::fork();
    if (child < 0)
        fail(std::string("No new process: ") + std::strerror(errno));
    return child;
}

void expect_success(const Command &command, int code)
{
    if (code)
        fail(Path(command.words[0]).filename().string() + " failed with status " + std::to_string(code));
}

} // namespace

void limit_memory(size_t megabytes)
{
    ::getrlimit(RLIMIT_AS, &usual_memory);
    const struct rlimit limit = {std::min<rlim_t>(megabytes << 20, usual_memory.rlim_cur), usual_memory.rlim_max};
    ::setrlimit(RLIMIT_AS, &limit);
}

pid_t begin_program(const Command &command)
{
    const pid_t self = ::getpid(), child = begin();
    if (!child) {
        if (command.with_us && (::prctl(PR_SET_PDEATHSIG, SIGTERM) || ::getppid() != self))
            ::_exit(126);
        const std::string file = command.quiet ? "/dev/null" : command.output.string();
        if (!file.empty() || command.to >= 0) {
            const int output = file.empty() ? command.to : ::open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (output < 0 || ::dup2(output, 1) < 0 || ((command.both || command.quiet) && ::dup2(output, 2) < 0))
                ::_exit(126);
        }
        become(command);
    }
    return child;
}

int status(const Command &command)
{
    return finished(begin_program(command));
}

std::optional<int> ended(pid_t program)
{
    int result = 0;
    if (::waitpid(program, &result, WNOHANG) != program)
        return std::nullopt;
    return code_of(result);
}

void run(const Command &command)
{
    expect_success(command, status(command));
}

void show_and_run(const Command &command)
{
    say("+ " + join(command.words, " "));
    run(command);
}

Said ask(const Command &command)
{
    int output[2], errors[2];
    if (::pipe2(output, O_CLOEXEC) || ::pipe2(errors, O_CLOEXEC))
        fail(std::string("No pipe: ") + std::strerror(errno));
    const pid_t child = begin();
    if (!child) {
        ::dup2(output[1], 1);
        ::dup2(errors[1], 2);
        become(command);
    }
    ::close(output[1]);
    ::close(errors[1]);
    Said said{};
    struct pollfd waiting[2] = {{output[0], POLLIN, 0}, {errors[0], POLLIN, 0}};
    std::string *const texts[2] = {&said.output, &said.errors};
    std::vector<char> part(1 << 16);
    for (int open = 2; open;) {
        if (::poll(waiting, 2, -1) < 0) {
            if (errno != EINTR)
                fail(std::string("poll: ") + std::strerror(errno));
            continue;
        }
        for (int i = 0; i < 2; ++i) {
            if (waiting[i].fd < 0 || !waiting[i].revents)
                continue;
            const ssize_t count = ::read(waiting[i].fd, part.data(), part.size());
            if (count > 0) {
                texts[i]->append(part.data(), size_t(count));
            } else if (count == 0 || errno != EINTR) {
                ::close(waiting[i].fd);
                waiting[i].fd = -1;
                --open;
            }
        }
    }
    said.code = finished(child);
    return said;
}

std::string answer(const Command &command)
{
    Said said = ask(command);
    std::fputs(said.errors.c_str(), stderr);
    expect_success(command, said.code);
    return std::move(said.output);
}

int follow(const Command &command, const std::function<void(std::string_view)> &take)
{
    int output[2];
    if (::pipe2(output, O_CLOEXEC))
        fail(std::string("No pipe: ") + std::strerror(errno));
    const pid_t child = begin();
    if (!child) {
        const int nothing = ::open("/dev/null", O_RDONLY);
        ::dup2(nothing, 0);
        ::dup2(output[1], 1);
        ::dup2(output[1], 2);
        become(command);
    }
    ::close(output[1]);
    const File from(output[0]);
    std::vector<char> part(1 << 16);
    for (ssize_t count; (count = ::read(from.number, part.data(), part.size())) != 0;) {
        if (count > 0)
            take({part.data(), size_t(count)});
        else if (errno != EINTR)
            break;
    }
    return finished(child);
}

void run_logged(const Command &command, const Path &log)
{
    make_folders(log.parent_path());
    const File file(::open(log.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666));
    if (file.number < 0)
        broken(log);
    write_all(file.number, "+ " + join(command.words, " ") + '\n', log);
    const int code = follow(command, [&](std::string_view text) { write_all(file.number, text, log); });
    if (!code)
        return;
    const Words all = lines(read(log));
    std::string end;
    for (size_t i = all.size() > 40 ? all.size() - 40 : 0; i < all.size(); ++i)
        end += all[i] + '\n';
    std::fputs(end.c_str(), stderr);
    fail(command.words[0] + " failed (" + std::to_string(code) + "); full log: " + log.string());
}

std::optional<Path> find_program(const std::string &name)
{
    for (const std::string &folder : split(variable("PATH"), ':'))
        if (const Path program = Path(folder) / name; !folder.empty() && is_file(program) && may_run(program))
            return program;
    return {};
}

std::string quoted(const std::string &word)
{
    const bool plain = !word.empty() && word.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789@%+=:,./-_")
                                            == word.npos;
    return plain ? word : "'" + replace(word, "'", "'\"'\"'") + "'";
}

std::string processor()
{
    struct utsname name;
    ::uname(&name);
    return name.machine;
}

std::map<std::string, std::string> rpm_settings(const std::optional<Path> &rpm)
{
    if (!rpm)
        return {};
    return {{"PATH", (*rpm / "usr/bin").string() + ':' + variable("PATH")},
            {"LD_LIBRARY_PATH", (*rpm / "usr/lib" / (processor() + "-linux-gnu")).string() + ':' + variable("LD_LIBRARY_PATH")},
            {"RPM_CONFIGDIR", *rpm / "usr/lib/rpm"}};
}

std::optional<Path> rpm_folder(const std::string &chosen)
{
    const Path folder = !chosen.empty() ? Path(chosen) : Path(variable("OPENWAVE_HOST_RPM", root() / "out/appdeploy-test/host-rpm"));
    return fs::exists(folder) ? std::optional(real(folder)) : std::nullopt;
}

// Options

Options::Options(const Words &given, std::string usage) : words(given), usage(std::move(usage))
{
    if (one_of("--help", words) || one_of("-h", words)) {
        say(this->usage);
        throw Leave{0};
    }
}

Words Options::values(const std::string &name)
{
    Words found;
    for (size_t i = 0; i < words.size();) {
        if (words[i] == name) {
            if (i + 1 == words.size())
                refuse(name + " needs a value");
            found.push_back(words[i + 1]);
            words.erase(words.begin() + long(i), words.begin() + long(i) + 2);
        } else if (starts(words[i], name + "=")) {
            found.push_back(words[i].substr(name.size() + 1));
            words.erase(words.begin() + long(i));
        } else {
            ++i;
        }
    }
    return found;
}

std::string Options::value(const std::string &name, const std::string &otherwise)
{
    const Words found = values(name);
    return found.empty() ? otherwise : found.back();
}

std::string Options::needed(const std::string &name)
{
    const std::string found = value(name);
    if (found.empty())
        refuse(name + " is missing");
    return found;
}

bool Options::flag(const std::string &name)
{
    return std::erase(words, name) > 0;
}

Words Options::rest(size_t least, size_t most)
{
    for (const std::string &word : words)
        if (starts(word, "--"))
            refuse("There is no option " + word);
    if (words.size() < least || words.size() > most)
        refuse("Wrong number of arguments");
    return words;
}

void Options::refuse(const std::string &problem) const
{
    throw WrongUsage(problem + "\n" + usage);
}
