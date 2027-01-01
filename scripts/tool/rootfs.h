// Puts the runtime tree together: what belongs on the phone from the base tree, the sysroot and the services' stage
#pragma once

#include "json.h"
#include "runtime.h"

struct Assembly {
    std::string target;
    Path sdk, sysroot, stage, output;
};

// Paths in a tree are written without a slash at the beginning.
bool runtime_path(const std::string &path, const Path &sysroot);                         // does it belong on the phone?
enum class Origin { base, sysroot, stage };
bool allowed_from(Origin origin, const std::string &path);
bool foreign_program(const Path &path, const std::string &target);                       // built for another processor
Words private_libraries(const std::string &path);                                        // folders it looks in before the system's
Words container_mount_points(const Path &tree);
inline const char *const container_settings = "usr/lib/systemd/system/openwave-ocean.service.d/30-android-container.conf";
Words needed_libraries(const Path &program, const std::string &target, const Path &sdk, const Path &tree, Json &changed_runpaths);

// Files by their path in the tree, in the order in which they were found
class Resources {
public:
    void set(const std::string &path, const Path &source);
    bool has(const std::string &path) const { return places.count(path); }
    const Path &at(const std::string &path) const { return items[places.at(path)].second; }
    void keep(const std::function<bool(const std::string &)> &wanted);
    std::vector<std::pair<std::string, Path>> items;

private:
    std::map<std::string, size_t> places;
};
// Files staged below a linked folder (/bin) move to where the link points (/usr/bin), unless the base has them
void follow_folder_links(Resources &resources, const Words &links);

void normalize_python(const Path &tree);
bool install_policy(const Path &tree, const Path &stage);
void normalize_trusted_files(const Path &tree);
void assemble(const Assembly &settings, const Path &base);
