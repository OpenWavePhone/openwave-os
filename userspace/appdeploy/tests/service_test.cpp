// Host test for packages that declare system-wide services: the [[service]] tables in
// Application.toml, the generated units, and the registry reconciliation.
#include "appdeploy/appdeploy.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace appdeploy;

static int failures = 0, checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

static std::string root;

static void make_directory(const std::string &path)
{
    std::string current;
    std::stringstream stream(path);
    std::string part;
    while (std::getline(stream, part, '/')) {
        if (part.empty()) { current += "/"; continue; }
        current += part + "/";
        ::mkdir(current.c_str(), 0755);
    }
}

static void write_file(const std::string &path, const std::string &text, unsigned mode)
{
    std::ofstream(path, std::ios::trunc) << text;
    ::chmod(path.c_str(), mode);
}

static std::string read_file(const std::string &path)
{
    std::ifstream in(path);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

static bool exists(const std::string &path)
{
    struct stat st;
    return !::lstat(path.c_str(), &st);
}

static std::string toml_for(const std::string &id, const std::string &services)
{
    return "schema = 1\nid = \"" + id + "\"\nname = \"Test " + id + "\"\nversion = \"1.0\"\nexecutable = \"bin/app\"\n" + services;
}

static bool rejects(const std::string &services, const std::string &needle)
{
    try {
        ApplicationDescriptor::parse(toml_for("org.test.app", services), "org.test.app");
    } catch (const Error &error) {
        return std::string(error.what()).find(needle) != std::string::npos;
    }
    return false;
}

static void install_bundle(const Config &config, const std::string &id, const std::string &services)
{
    const std::string bundle = config.root + config.applications + "/" + id;
    make_directory(bundle + "/bin");
    write_file(bundle + "/bin/app", "#!/bin/sh\n", 0755);
    write_file(bundle + "/bin/svc", "#!/bin/sh\n", 0755);
    write_file(bundle + "/bin/other", "#!/bin/sh\n", 0755);
    write_file(bundle + "/Application.toml", toml_for(id, services), 0644);
}

static std::string table(const std::string &name, const std::string &executable = "bin/svc")
{
    return "[[service]]\nname = \"" + name + "\"\nexecutable = \"" + executable + "\"\n";
}

int main()
{
    char pattern[] = "/tmp/appdeploy-service-test-XXXXXX";
    if (!::mkdtemp(pattern)) return 2;
    root = pattern;

    // The declaration.
    {
        const auto d = ApplicationDescriptor::parse(toml_for("org.test.app", table("sync")
            + "[[service]]\nname = \"push\"\nexecutable = \"bin/other\"\narguments = [\"--quiet\", \"a b\"]\nrestart = \"always\"\n"), "org.test.app");
        CHECK(d.services.size() == 2);
        CHECK(d.services[0].restart == "on-failure");
        CHECK(d.services[1].restart == "always" && d.services[1].arguments.size() == 2);
        CHECK(d.unit_name(d.services[0]) == "org.test.app.sync.service");
        CHECK(ApplicationDescriptor::parse(toml_for("org.test.app", ""), "org.test.app").services.empty());
    }
    CHECK(rejects("[[service]]\nname = \"a\"\nexecutable = \"bin/svc\"\nuser = \"root\"\n", "unknown key service.user"));
    CHECK(rejects(table("Bad_Name"), "invalid"));
    CHECK(rejects(table("a") + table("a"), "declared twice"));
    CHECK(rejects(table("a", "svc"), "below bin/"));
    CHECK(rejects(table("a", "/bin/svc"), "below bin/"));
    CHECK(rejects(table("a", "bin/../x"), "below bin/"));
    CHECK(rejects("[[service]]\nname = \"a\"\nexecutable = \"bin/svc\"\nrestart = \"never\"\n", "restart"));
    CHECK(rejects(table("a") + table("b") + table("c") + table("d") + table("e"), "at most 4 services"));
    CHECK(rejects("[[service]]\nname = \"a\"\nexecutable = \"bin/svc\"\narguments = [\"x\\ny\"]\n", "control"));
    CHECK(rejects("service = 3\n", "array of tables"));

    // The generated unit.
    {
        const auto d = ApplicationDescriptor::parse(toml_for("org.test.app", "[[service]]\nname = \"s\"\nexecutable = \"bin/svc\"\n"
            "arguments = [\"a\\\"b$c%d\\\\e\"]\n"), "org.test.app");
        const std::string unit = d.service_unit(d.services[0], "/Applications/org.test.app");
        CHECK(unit.find("DynamicUser=yes\nUser=" + d.service_user() + "\n") != std::string::npos);
        CHECK(d.service_user().size() == 20 && d.service_user().rfind("svc-", 0) == 0);
        CHECK(unit.find("ExecStart=\"/Applications/org.test.app/bin/svc\" \"a\\\"b$$c%%d\\\\e\"\n") != std::string::npos);
        CHECK(unit.find("NoNewPrivileges=yes\nCapabilityBoundingSet=\n") != std::string::npos);
        CHECK(unit.find("ProtectSystem=strict") != std::string::npos);
        CHECK(unit.find("NoExecPaths=/Applications\nExecPaths=/Applications/org.test.app\n") != std::string::npos);
        CHECK(unit.find("User=root") == std::string::npos);
        CHECK(unit.find("SELinuxContext=system_u:system_r:openwave_app_service_t:s0\n") != std::string::npos);
        CHECK(unit.find("RequiresMountsFor=/Data /Applications") != std::string::npos);
        CHECK(unit.find("StateDirectory=org.test.app\n") != std::string::npos);
    }

    // The registry.
    Config config;
    config.root = root;
    config.owner_uid = ::getuid();
    for (const char *path : {"/Applications", "/Data/Services"}) make_directory(root + path);
    Registry registry(config);

    install_bundle(config, "org.test.one", table("sync") + table("push", "bin/other"));
    CHECK(registry.register_bundle("org.test.one", "1.0"));
    const std::string services = root + config.services_dir;
    const std::string unit_one = services + "/org.test.one.sync.service";
    CHECK(exists(unit_one) && exists(services + "/org.test.one.push.service"));
    char target[256] = {};
    const ssize_t size = ::readlink((services + "/multi-user.target.wants/org.test.one.sync.service").c_str(), target, sizeof(target) - 1);
    CHECK(size > 0 && std::string(target, size_t(size)) == "../org.test.one.sync.service");
    CHECK(read_file(unit_one).find("DynamicUser=yes\n") != std::string::npos);
    std::string detail;
    CHECK(registry.state("org.test.one", "1.0", &detail) == Registry::State::Current);

    // A second package extends the first one's id and gets its own user name.
    install_bundle(config, "org.test.one.two", table("sync"));
    CHECK(registry.register_bundle("org.test.one.two", "1.0"));
    {
        const auto one = ApplicationDescriptor::parse(toml_for("org.test.one", ""), "org.test.one");
        const auto two = ApplicationDescriptor::parse(toml_for("org.test.one.two", ""), "org.test.one.two");
        CHECK(one.service_user() != two.service_user());
        CHECK(read_file(services + "/org.test.one.two.sync.service").find("User=" + two.service_user() + "\n") != std::string::npos);
    }

    // Registering again changes nothing; a damaged unit is found and repaired.
    const std::string before = read_file(unit_one);
    CHECK(registry.register_bundle("org.test.one", "1.0"));
    CHECK(read_file(unit_one) == before);
    write_file(unit_one, "[Service]\nUser=root\n", 0644);
    CHECK(registry.state("org.test.one", "1.0", &detail) == Registry::State::Stale);
    CHECK(detail.find("differs") != std::string::npos);
    CHECK(registry.register_bundle("org.test.one", "1.0"));
    CHECK(read_file(unit_one).find("User=root") == std::string::npos);
    CHECK(registry.state("org.test.one", "1.0", &detail) == Registry::State::Current);

    // A service dropped from the declaration loses its unit, the other package is untouched.
    write_file(root + "/Applications/org.test.one/Application.toml", toml_for("org.test.one", table("sync")), 0644);
    CHECK(registry.state("org.test.one", "1.0", &detail) == Registry::State::Stale);
    CHECK(registry.register_bundle("org.test.one", "1.0"));
    CHECK(!exists(services + "/org.test.one.push.service") && !exists(services + "/multi-user.target.wants/org.test.one.push.service"));
    CHECK(exists(unit_one) && exists(services + "/org.test.one.two.sync.service"));

    // A service whose executable is missing is refused, and nothing is written for it.
    install_bundle(config, "org.test.three", table("x", "bin/missing"));
    bool refused = false;
    try { registry.register_bundle("org.test.three", "1.0"); } catch (const Error &) { refused = true; }
    CHECK(refused && !exists(services + "/org.test.three.x.service"));

    // Removing a package removes only its own units.
    registry.unregister_bundle("org.test.one");
    CHECK(!exists(unit_one) && !exists(services + "/multi-user.target.wants/org.test.one.sync.service"));
    CHECK(exists(services + "/org.test.one.two.sync.service") && exists(services + "/multi-user.target.wants/org.test.one.two.sync.service"));
    install_bundle(config, "org.test.four", table("s"));
    CHECK(registry.register_bundle("org.test.four", "1.0"));
    CHECK(exists(services + "/org.test.four.s.service"));

    // A link where a directory belongs is not followed.
    const std::string evil = root + "/Data/Services-evil";
    make_directory(evil);
    ::rename((root + "/Data/Services").c_str(), (root + "/Data/Services-real").c_str());
    ::symlink(evil.c_str(), (root + "/Data/Services").c_str());
    install_bundle(config, "org.test.five", table("s"));
    refused = false;
    try { registry.register_bundle("org.test.five", "1.0"); } catch (const Error &) { refused = true; }
    CHECK(refused);

    std::string clean = "rm -rf '" + root + "'";
    if (std::system(clean.c_str())) std::fprintf(stderr, "could not remove %s\n", root.c_str());
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
