// What every command needs: text, files, other programs and options.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <sys/stat.h>

namespace fs = std::filesystem;
using Path = fs::path;
using Words = std::vector<std::string>;

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct WrongUsage : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Leave {
    int code;
};
[[noreturn]] void fail(const std::string &message);

const Path &root();                                                            // OpenWave's source folder
std::string variable(const char *name, const std::string &otherwise = {});     // an environment variable, if it isn't empty
std::string target();                                                          // OPENWAVE_TARGET_TRIPLE, or x86_64
inline const char *const default_target = "x86_64-unknown-openwave";

// Text
void say(const std::string &line);                                             // one line on the standard output
bool starts(std::string_view text, std::string_view with);
bool ends(std::string_view text, std::string_view with);
bool has(std::string_view text, std::string_view part);
bool one_of(std::string_view text, const Words &list);
std::string strip(std::string_view text, std::string_view characters = " \t\r\n");
std::string replace(std::string text, std::string_view before, std::string_view after);
std::string join(const Words &words, std::string_view between);
Words split(std::string_view text, char at);                                   // with empty parts
Words fields(std::string_view text);                                           // the words between blanks
Words lines(std::string_view text);
std::pair<std::string, std::string> cut(const std::string &text, std::string_view at);   // before and after the first one
bool is_number(std::string_view text);
std::string octal(unsigned number);
std::string random_name();

// Files. "Link" always means a symbolic link, and a link to a file or folder counts as one where nothing else is said.
bool present(const Path &path);                                                // also true for a broken link
bool is_link(const Path &path);
bool is_file(const Path &path);
bool is_folder(const Path &path);
bool may_run(const Path &path);
std::string link_target(const Path &path);
struct stat information(const Path &path);                                     // of the link itself
std::string read(const Path &path);
std::string beginning(const Path &path, size_t length);
void write(const Path &path, std::string_view text);
bool write_if_changed(const Path &path, const std::string &text);               // makes its folders too; true if it has changed
mode_t mode_of(const Path &path);
void set_mode(const Path &path, mode_t mode);
void make_folders(const Path &path);
void make_link(const std::string &to, const Path &path);
void remove_file(const Path &path);                                                 // a file or link, if it is there
void remove_tree(const Path &path);
void copy_over(const Path &from, const Path &to);                              // contents, mode and time
void copy_details(const Path &from, const Path &to);                           // only mode and time
// into a folder that may exist, without the files and folders named LEFT_OUT
void copy_tree(const Path &from, const Path &to, bool keep_links, const std::string &left_out = {});
void move(const Path &from, const Path &to);                                   // to another disk as well
Path real(const Path &path);                                                   // without links; the end may be missing
Path existing(const Path &path);                                               // the same, but it has to be there
bool below(const Path &path, const Path &folder);                              // or the folder itself
std::string path_below(const Path &path, const Path &to);
std::string tidy(const std::string &path);                                     // without "//", "/./" and a "/" at the end
// For Ninja: TARGET has to be made again when one of these files changes
void write_depfile(const Path &file, const std::string &target, const Words &inputs);

Words names_in(const Path &folder);                                            // in the order of the file system
std::vector<Path> files_like(const Path &folder, const std::string &pattern);  // sorted
std::vector<Path> everything_in(const Path &folder);                           // folders too, all the way down
// Every folder from the top down: its path, its folders (remove a name to leave it out) and its other files
void walk(const Path &top, bool through_links, const std::function<void(const Path &, Words &, Words &)> &visit);

class TemporaryFolder {
public:
    explicit TemporaryFolder(const std::string &prefix = "openwave-", const Path &in = {});
    ~TemporaryFolder();
    TemporaryFolder(const TemporaryFolder &) = delete;
    TemporaryFolder &operator=(const TemporaryFolder &) = delete;
    const Path path;
};

// Other programs
struct Command {
    Words words;
    std::map<std::string, std::string> with = {};                              // more environment variables
    Words without = {};                                                        // and those to leave out
    Path folder = {};
    Path output = {};                                                          // a file for what it prints
    int to = -1;                                                               // or one that is open already
    bool both = false;                                                         // errors go there as well
    bool quiet = false;
    bool only_with = false;                                                    // no other environment variables than WITH
    bool with_us = false;                                                      // it is stopped when this program ends
};
struct Said {
    int code;
    std::string output, errors;
};
void limit_memory(size_t megabytes);                                           // of this program, not of those it starts
int status(const Command &command);
pid_t begin_program(const Command &command);                                  // without waiting for it
std::optional<int> ended(pid_t program);                                       // its exit code, if it has ended
void run(const Command &command);                                              // fails if the program does
void show_and_run(const Command &command);
Said ask(const Command &command);
std::string answer(const Command &command);                                    // what it printed; fails if the program does
// Gives TAKE what the program prints, errors included, while it runs. It gets no input.
int follow(const Command &command, const std::function<void(std::string_view)> &take);
void run_logged(const Command &command, const Path &log);                      // adds to LOG, and shows its end if the program fails
std::optional<Path> find_program(const std::string &name);
std::string quoted(const std::string &word);                                   // for a shell
std::string processor();                                                       // of this computer
std::map<std::string, std::string> rpm_settings(const std::optional<Path> &rpm);
std::optional<Path> rpm_folder(const std::string &chosen);                     // where rpm is, if not installed

// --name VALUE, --name=VALUE and --name, in any order
class Options {
public:
    Options(const Words &words, std::string usage);
    std::string value(const std::string &name, const std::string &otherwise = {});
    std::string needed(const std::string &name);
    Words values(const std::string &name);
    bool flag(const std::string &name);
    Words rest(size_t least, size_t most);                                     // what is left, without unknown options
    [[noreturn]] void refuse(const std::string &problem) const;

private:
    Words words;
    std::string usage;
};
