#include "appdeploy/appdeploy.hpp"
#include "util.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <set>

#include <selinux/label.h>
#include <selinux/selinux.h>

namespace appdeploy {

std::string Registry::bundle_dir(const std::string &id) const { return config_.path(config_.applications + "/" + id); }
std::string Registry::manifest_path(const std::string &id) const { return bundle_dir(id) + "/manifest.json"; }
std::string Registry::toml_path(const std::string &id) const { return bundle_dir(id) + "/Application.toml"; }

namespace {
bool sound_file(int bundle_fd, const std::string &relative, bool executable, std::uint32_t owner)
{
    int directory = ::dup(bundle_fd);
    const auto parts = util::split(relative, '/');
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        const int next = ::openat(directory, parts[i].c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        ::close(directory);
        if (next < 0) return false;
        struct stat st;
        if (::fstat(next, &st) || st.st_uid != owner || (st.st_mode & 022)) { ::close(next); return false; }
        directory = next;
    }
    struct stat st;
    const bool ok = !::fstatat(directory, parts.back().c_str(), &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode)
        && st.st_uid == owner && !(st.st_mode & 022) && st.st_nlink == 1 && (!executable || (st.st_mode & 0100));
    ::close(directory);
    return ok;
}

struct Bundle {
    int fd = -1;
    ~Bundle() { if (fd >= 0) ::close(fd); }
};

ApplicationDescriptor read_descriptor(const Config &config, int bundle_fd, const std::string &id,
                                      const std::string &expected_version)
{
    const std::string text = util::read_regular_file(bundle_fd, "Application.toml", 64 * 1024, config.owner_uid);
    if (text.empty()) throw Error("Application.toml of " + id + " is missing or unsafe");
    ApplicationDescriptor descriptor = ApplicationDescriptor::parse(text, id);
    if (!expected_version.empty() && descriptor.version != expected_version)
        throw Error("Application.toml of " + id + " declares version " + descriptor.version + ", not " + expected_version);
    return descriptor;
}

int open_bundle(const Registry &registry, const Config &config, const std::string &id)
{
    const int fd = util::open_directory_nofollow(registry.bundle_dir(id));
    if (fd < 0) throw Error("the directory of " + id + " is missing or a link");
    struct stat st;
    if (::fstat(fd, &st) || st.st_uid != config.owner_uid || (st.st_mode & 022)) {
        ::close(fd);
        throw Error("the directory of " + id + " is not root-owned or is writable by others");
    }
    return fd;
}

int ensure_directory(int parent, const char *name, std::uint32_t owner)
{
    int fd = ::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT && !::mkdirat(parent, name, 0755))
        fd = ::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || ::fstat(fd, &st) || st.st_uid != owner || (st.st_mode & 022)) {
        if (fd >= 0) ::close(fd);
        throw Error(std::string("the bundle directory ") + name + " is missing, is a link, or is not root-owned");
    }
    return fd;
}

int open_applications(int bundle_fd, std::uint32_t owner, bool create)
{
    if (!create) {
        const int shared = ::openat(bundle_fd, "share", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (shared < 0) return -1;
        const int applications = ::openat(shared, "applications", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        ::close(shared);
        return applications;
    }
    const int shared = ensure_directory(bundle_fd, "share", owner);
    int applications = -1;
    try {
        applications = ensure_directory(shared, "applications", owner);
    } catch (...) {
        ::close(shared);
        throw;
    }
    ::close(shared);
    return applications;
}

// The directory below the configured root, created with real directories only: every component
// must be a root-owned directory that others cannot write to, and nothing may be a link.
int open_system_directory(const Config &config, const std::string &absolute, bool create)
{
    int directory = ::open(config.root.empty() ? "/" : config.root.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) throw Error("cannot open the system root: " + util::errno_text(errno));
    for (const auto &part : util::split(absolute, '/')) {
        if (part.empty()) continue;
        int next = ::openat(directory, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0 && errno == ENOENT && create && !::mkdirat(directory, part.c_str(), 0755))
            next = ::openat(directory, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        const int saved = errno;
        ::close(directory);
        if (next < 0) {
            if (saved == ENOENT && !create) return -1;
            throw Error("cannot open " + absolute + ": " + util::errno_text(saved));
        }
        struct stat st;
        if (::fstat(next, &st) || st.st_uid != config.owner_uid || (st.st_mode & 022)) {
            ::close(next);
            throw Error(absolute + " is a link, is not root-owned, or is writable by others");
        }
        directory = next;
    }
    return directory;
}

constexpr const char *kWantsDirectory = "multi-user.target.wants";

// "<id>.<name>.service": the part after the id has no dot, so a package whose id extends another
// package's id can never match that package's units.
bool unit_of(const std::string &id, const std::string &file)
{
    if (!util::starts_with(file, id + ".") || !util::ends_with(file, ".service")) return false;
    const std::string middle = file.substr(id.size() + 1, file.size() - id.size() - 1 - 8);
    return !middle.empty() && middle.find('.') == std::string::npos;
}

std::vector<std::string> installed_units(int directory, const std::string &id)
{
    std::vector<std::string> out;
    const int copy = ::dup(directory);
    DIR *stream = ::fdopendir(copy);
    if (!stream) { ::close(copy); return out; }
    while (dirent *entry = ::readdir(stream))
        if (unit_of(id, entry->d_name)) out.emplace_back(entry->d_name);
    ::closedir(stream);
    return out;
}

void remove_unit_files(int services, int wants, const std::string &unit)
{
    if (wants >= 0) ::unlinkat(wants, unit.c_str(), 0);
    ::unlinkat(services, unit.c_str(), 0);
    ::unlinkat(services, (unit + ".tmp").c_str(), 0);
}

// Make the generated units match the declaration: write the declared ones, remove the others.
void sync_services(const Config &config, int bundle_fd, const ApplicationDescriptor &descriptor)
{
    const std::string bundle = config.applications + "/" + descriptor.id;
    std::set<std::string> wanted;
    for (const auto &service : descriptor.services) {
        if (!sound_file(bundle_fd, service.executable, true, config.owner_uid))
            throw Error("the service executable " + service.executable + " of " + descriptor.id + " is missing or unsafe");
        wanted.insert(descriptor.unit_name(service));
    }
    const bool any = !wanted.empty();
    const int services = open_system_directory(config, config.services_dir, any);
    if (services < 0) return;
    int wants = -1;
    try {
        wants = open_system_directory(config, config.services_dir + "/" + kWantsDirectory, any);
        for (const auto &unit : installed_units(services, descriptor.id))
            if (!wanted.count(unit)) remove_unit_files(services, wants, unit);
        if (any) {
            for (const auto &service : descriptor.services) {
                const std::string unit = descriptor.unit_name(service);
                util::write_file_atomic(services, unit.c_str(), descriptor.service_unit(service, bundle), 0644);
                ::unlinkat(wants, unit.c_str(), 0);
                if (::symlinkat(("../" + unit).c_str(), wants, unit.c_str()))
                    throw Error("cannot enable " + unit + ": " + util::errno_text(errno));
            }
            ::fsync(wants);
        }
        ::fsync(services);
    } catch (...) {
        if (wants >= 0) ::close(wants);
        ::close(services);
        throw;
    }
    if (wants >= 0) ::close(wants);
    ::close(services);
}

void remove_services(const Config &config, const std::string &id)
{
    const int services = open_system_directory(config, config.services_dir, false);
    if (services < 0) return;
    const int wants = open_system_directory(config, config.services_dir + "/" + kWantsDirectory, false);
    for (const auto &unit : installed_units(services, id)) remove_unit_files(services, wants, unit);
    if (wants >= 0) ::close(wants);
    ::fsync(services);
    ::close(services);
}

// Empty when the units on disk match the declaration, otherwise what differs.
std::string services_difference(const Config &config, const ApplicationDescriptor &descriptor)
{
    const std::string bundle = config.applications + "/" + descriptor.id;
    const int services = open_system_directory(config, config.services_dir, false);
    std::set<std::string> wanted;
    std::string problem;
    try {
        for (const auto &service : descriptor.services) wanted.insert(descriptor.unit_name(service));
        if (services < 0) return wanted.empty() ? std::string() : "the service units are missing";
        const int wants = open_system_directory(config, config.services_dir + "/" + kWantsDirectory, false);
        for (const auto &unit : installed_units(services, descriptor.id))
            if (!wanted.count(unit)) problem = "the unit " + unit + " is no longer declared";
        if (!wanted.empty()) {
            for (const auto &service : descriptor.services) {
                const std::string unit = descriptor.unit_name(service);
                struct stat st;
                std::string have;
                if (!::fstatat(services, unit.c_str(), &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode))
                    have = util::read_regular_file(services, unit.c_str(), 64 * 1024, config.owner_uid);
                if (have != descriptor.service_unit(service, bundle)) problem = "the unit " + unit + " is missing or differs from Application.toml";
                char target[256];
                const ssize_t size = wants < 0 ? -1 : ::readlinkat(wants, unit.c_str(), target, sizeof(target) - 1);
                if (size < 0 || std::string(target, std::size_t(size)) != "../" + unit) problem = "the unit " + unit + " is not enabled";
            }
        }
        if (wants >= 0) ::close(wants);
    } catch (...) {
        if (services >= 0) ::close(services);
        throw;
    }
    if (services >= 0) ::close(services);
    return problem;
}
}

bool Registry::register_bundle(const std::string &id, const std::string &expected_version)
{
    Bundle bundle;
    bundle.fd = open_bundle(*this, config_, id);
    const ApplicationDescriptor descriptor = read_descriptor(config_, bundle.fd, id, expected_version);
    sync_services(config_, bundle.fd, descriptor);
    if (!descriptor.launchable()) {
        ::unlinkat(bundle.fd, "manifest.json", 0);
        ::unlinkat(bundle.fd, ".manifest.appdeploy", 0);
        return false;
    }
    if (!sound_file(bundle.fd, descriptor.executable, true, config_.owner_uid))
        throw Error("the executable " + descriptor.executable + " of " + id + " is missing or unsafe");
    if (!descriptor.icon.empty() && !sound_file(bundle.fd, descriptor.icon, false, config_.owner_uid))
        throw Error("the icon " + descriptor.icon + " of " + id + " is missing or unsafe");
    util::write_file_atomic(bundle.fd, "manifest.json", descriptor.manifest_json(), 0644);
    util::write_file_atomic(bundle.fd, ".manifest.appdeploy", "appdeploy\n", 0644);
    const int applications = open_applications(bundle.fd, config_.owner_uid, true);
    try {
        util::write_file_atomic(applications, (id + ".desktop").c_str(), descriptor.desktop_entry(config_.applications + "/" + id), 0644);
    } catch (...) {
        ::close(applications);
        throw;
    }
    ::fsync(applications);
    ::close(applications);
    return true;
}

void Registry::unregister_bundle(const std::string &id)
{
    remove_services(config_, id);
    const int fd = util::open_directory_nofollow(bundle_dir(id));
    if (fd < 0) return;
    ::unlinkat(fd, "manifest.json", 0);
    ::unlinkat(fd, ".manifest.json.tmp", 0);
    ::unlinkat(fd, ".manifest.appdeploy", 0);
    ::unlinkat(fd, ".manifest.appdeploy.tmp", 0);
    const int applications = open_applications(fd, config_.owner_uid, false);
    if (applications >= 0) {
        ::unlinkat(applications, (id + ".desktop").c_str(), 0);
        ::unlinkat(applications, (id + ".desktop.tmp").c_str(), 0);
        ::close(applications);
        // The directories that held the generated entry go with it when nothing else is in them,
        // so the bundle folder can be removed with the package.
        const int shared = ::openat(fd, "share", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (shared >= 0) {
            ::unlinkat(shared, "applications", AT_REMOVEDIR);
            ::close(shared);
            ::unlinkat(fd, "share", AT_REMOVEDIR);
        }
    }
    ::fsync(fd);
    ::close(fd);
}

bool Registry::registered(const std::string &id) const
{
    const int fd = util::open_directory_nofollow(bundle_dir(id));
    if (fd < 0) return false;
    struct stat st;
    const bool present = !::fstatat(fd, "manifest.json", &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode);
    ::close(fd);
    return present;
}

Registry::State Registry::state(const std::string &id, const std::string &expected_version, std::string *detail) const
{
    Bundle bundle;
    bundle.fd = util::open_directory_nofollow(bundle_dir(id));
    if (bundle.fd < 0) { if (detail) *detail = "bundle directory is missing"; return State::Missing; }
    ApplicationDescriptor descriptor;
    try {
        descriptor = read_descriptor(config_, bundle.fd, id, expected_version);
    } catch (const Error &error) {
        if (detail) *detail = error.what();
        return State::Invalid;
    }
    const std::string services = services_difference(config_, descriptor);
    if (!services.empty()) {
        if (detail) *detail = services;
        return State::Stale;
    }
    struct stat st;
    const bool exists = !::fstatat(bundle.fd, "manifest.json", &st, AT_SYMLINK_NOFOLLOW);
    if (!descriptor.launchable()) {
        if (detail && exists) *detail = "a library must not have a manifest";
        return exists ? State::Stale : State::Current;
    }
    if (!exists) { if (detail) *detail = "manifest.json is missing"; return State::Missing; }
    const std::string current = util::read_regular_file(bundle.fd, "manifest.json", 64 * 1024, config_.owner_uid);
    if (current != descriptor.manifest_json()) { if (detail) *detail = "manifest.json differs from Application.toml"; return State::Stale; }
    const int applications = open_applications(bundle.fd, config_.owner_uid, false);
    std::string desktop;
    if (applications >= 0) {
        struct stat desktop_stat;
        if (!::fstatat(applications, (id + ".desktop").c_str(), &desktop_stat, AT_SYMLINK_NOFOLLOW) && S_ISREG(desktop_stat.st_mode))
            desktop = util::read_regular_file(applications, (id + ".desktop").c_str(), 64 * 1024, config_.owner_uid);
        ::close(applications);
    }
    if (desktop != descriptor.desktop_entry(config_.applications + "/" + id)) {
        if (detail) *detail = "the desktop entry is missing or differs from Application.toml";
        return State::Stale;
    }
    return State::Current;
}

struct Labeler::Impl {
    const Config *config = nullptr;
    struct selabel_handle *handle = nullptr;
};

Labeler::Labeler(const Config &config) : p(new Impl)
{
    p->config = &config;
    if (is_selinux_enabled() != 1 && config.selinux_file_contexts.empty()) {
        if (config.root.empty() && ::geteuid() == 0)
            throw Error("SELinux is not reachable from the package helper; refusing to install unlabelled files");
        return;
    }
    if (!config.selinux_file_contexts.empty()) {
        struct selinux_opt options[] = {{SELABEL_OPT_PATH, config.selinux_file_contexts.c_str()}};
        p->handle = selabel_open(SELABEL_CTX_FILE, options, 1);
    } else p->handle = selabel_open(SELABEL_CTX_FILE, nullptr, 0);
    if (!p->handle) throw Error(std::string("cannot open the SELinux file contexts: ") + std::strerror(errno));
}

Labeler::~Labeler()
{
    if (p && p->handle) selabel_close(p->handle);
}

bool Labeler::enabled() const { return p->handle != nullptr; }

void Labeler::label(const std::string &absolute_path, std::uint32_t mode) const
{
    if (!p->handle) return;
    char *context = nullptr;
    if (selabel_lookup_raw(p->handle, &context, absolute_path.c_str(), int(mode & S_IFMT)))
        throw Error("no SELinux label is defined for " + absolute_path);
    const std::string real = p->config->path(absolute_path);
    const int rc = ::lsetxattr(real.c_str(), "security.selinux", context, std::strlen(context) + 1, 0);
    const int saved = errno;
    freecon(context);
    if (rc) throw Error("cannot label " + absolute_path + ": " + util::errno_text(saved));
}

std::string Labeler::expected(const std::string &absolute_path, std::uint32_t mode) const
{
    if (!p->handle) return {};
    char *context = nullptr;
    if (selabel_lookup_raw(p->handle, &context, absolute_path.c_str(), int(mode & S_IFMT))) return {};
    std::string out = context;
    freecon(context);
    return out;
}

std::string Labeler::current(const std::string &absolute_path) const
{
    char buffer[256];
    const ssize_t size = ::lgetxattr(p->config->path(absolute_path).c_str(), "security.selinux", buffer, sizeof(buffer) - 1);
    if (size <= 0) return {};
    return std::string(buffer, buffer + (buffer[size - 1] == '\0' ? size - 1 : size));
}

namespace {
void walk(const Labeler &labeler, const Config &config, const std::string &logical, int directory_fd, std::size_t depth)
{
    if (depth > 64) throw Error("directory tree is too deep");
    DIR *stream = ::fdopendir(directory_fd);
    if (!stream) { ::close(directory_fd); return; }
    std::vector<std::string> names;
    while (dirent *entry = ::readdir(stream))
        if (std::strcmp(entry->d_name, ".") && std::strcmp(entry->d_name, "..")) names.emplace_back(entry->d_name);
    for (const auto &name : names) {
        struct stat st;
        if (::fstatat(dirfd(stream), name.c_str(), &st, AT_SYMLINK_NOFOLLOW)) continue;
        const std::string child = logical + "/" + name;
        labeler.label(child, st.st_mode);
        if (S_ISDIR(st.st_mode)) {
            const int next = ::openat(dirfd(stream), name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (next >= 0) walk(labeler, config, child, next, depth + 1);
        }
    }
    ::closedir(stream);
}
}

void Labeler::label_tree(const std::string &absolute_dir) const
{
    if (!p->handle) return;
    const int fd = util::open_directory_nofollow(p->config->path(absolute_dir));
    if (fd < 0) throw Error("cannot open " + absolute_dir + " to label it");
    struct stat st;
    if (!::fstat(fd, &st)) label(absolute_dir, st.st_mode);
    walk(*this, *p->config, absolute_dir, fd, 0);
}

}
