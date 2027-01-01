// install-prebuilt, prebuilt-path and verify-kernel-compiler: the compilers that build/prebuilts/manifest.json pins
#include "base.h"
#include "digest.h"
#include "download.h"
#include "json.h"
#include "parts.h"
#include "programs.h"

#include <algorithm>
#include <set>

#include <sys/stat.h>

namespace {

const char *const record_file = ".prebuilt.json", *const sum_file = ".archive-sha256";

struct Processor {
    const char *name;
    int machine;
    const char *backend, *triple;
};
const Processor processors[] = {{"x86_64", x86_64_machine, "x86-64", "x86_64-linux-gnu"}, {"aarch64", arm64_machine, "aarch64", "aarch64-linux-gnu"}};

const Processor *processor_named(const std::string &name)
{
    for (const Processor &each : processors)
        if (name == each.name)
            return &each;
    return nullptr;
}

std::string host_of(const Json &artifact)
{
    return artifact.word("host_os") + '-' + artifact.word("host_arch");
}

Json read_manifest(const Path &file)
{
    Json manifest;
    try {
        manifest = Json::parse(read(file));
    } catch (const std::exception &problem) {
        fail("cannot read prebuilt manifest " + file.string() + ": " + problem.what());
    }
    const std::string in = file.string() + ": ";
    const Json *schema = manifest.find("schema"), *toolchains = manifest.find("toolchains");
    if (!schema || !(*schema == Json(1)))
        fail(in + "unsupported manifest schema");
    if (!toolchains || toolchains->members.empty())
        fail(in + "no toolchains are declared");
    for (const auto &[name, toolchain] : toolchains->members) {
        for (const char *key : {"version", "install_dir", "required_binaries", "artifacts"})
            if (!toolchain.find(key))
                fail(in + "toolchain " + name + " has no \"" + key + '"');
        std::set<std::string> seen;
        for (const Json &artifact : toolchain.find("artifacts")->items) {
            for (const char *key : {"host_os", "host_arch", "targets", "url", "sha256", "format"})
                if (!artifact.find(key))
                    fail(in + "an artifact of " + name + " has no \"" + key + '"');
            const std::string sum = artifact.word("sha256");
            if (sum.size() != 64 || sum.find_first_not_of("0123456789abcdef") != sum.npos)
                fail(in + name + ' ' + artifact.word("host_arch") + " has an invalid sha256");
            if (!one_of(artifact.word("format"), {"tar.gz", "tar.xz", "tar.bz2"}))
                fail(in + name + " uses the unsupported archive format " + artifact.word("format"));
            if (!processor_named(artifact.word("host_arch")))
                fail(in + name + " names the unknown host architecture " + artifact.word("host_arch"));
            const std::string identity = strip(host_of(artifact) + ' ' + artifact.word("triple"));
            if (!seen.insert(identity).second)
                fail(in + name + " declares " + identity + " twice");
        }
    }
    return manifest;
}

// The toolchain that the options name, and the computer that it has to run on
struct Choice {
    explicit Choice(Options &options)
        : manifest(read_manifest(options.needed("--manifest"))), id(options.needed("--id")), folder(options.needed("--prebuilt-root")),
          system(options.value("--host-os", "linux")), processor(options.value("--host-arch", ::processor())), triple(options.value("--triple"))
    {
        const Json &toolchains = *manifest.find("toolchains");
        toolchain = toolchains.find(id);
        if (toolchain)
            return;
        Words names;
        for (const auto &each : toolchains.members)
            names.push_back(each.first);
        fail("unknown prebuilt toolchain " + id + "; the manifest declares: " + join(names, ", "));
    }

    std::string version() const { return toolchain->word("version"); }

    const Json *find() const
    {
        for (const Json &each : toolchain->find("artifacts")->items)
            if (each.word("host_os") == system && each.word("host_arch") == processor && (triple.empty() || each.word("triple") == triple))
                return &each;
        return nullptr;
    }

    const Json &artifact(const std::string &target = {}) const
    {
        const Json *found = find();
        if (!found) {
            std::set<std::string> offered;
            for (const Json &each : toolchain->find("artifacts")->items)
                offered.insert(host_of(each) + (each.is("triple") ? " (" + each.word("triple") + ")" : ""));
            fail(id + ' ' + version() + " has no pinned prebuilt for host " + system + '-' + processor + (triple.empty() ? "" : " for " + triple)
                 + "; the manifest provides: " + join(Words(offered.begin(), offered.end()), ", "));
        }
        if (!target.empty() && !one_of(target, found->words("targets")) && triple != target)
            fail(id + ' ' + version() + " for host " + system + '-' + processor + " cannot target " + target + "; it supports: "
                 + join(found->words("targets"), ", "));
        return *found;
    }

    std::string filled(std::string text) const
    {
        text = replace(text, "{version}", version());
        text = replace(text, "{host}", system + '-' + processor);
        text = replace(text, "{host_os}", system);
        text = replace(text, "{host_arch}", processor);
        return replace(text, "{triple}", triple);
    }

    Path place() const
    {
        std::string below = filled(toolchain->word("install_dir"));
        if (starts(below, "out/prebuilt/"))
            below.erase(0, std::string("out/prebuilt/").size());
        return folder / below;
    }

    const Json manifest;
    const std::string id;
    const Path folder;
    const std::string system, processor, triple;
    const Json *toolchain;
};

bool installed(const Path &folder, const std::string &sum)
{
    return is_file(folder / sum_file) && strip(read(folder / sum_file)) == sum;
}

// Unpacks an archive that must hold one folder, with nothing in it that leads out of it. Returns that folder.
Path unpack(const Path &archive, const Path &folder)
{
    for (const std::string &name : lines(answer({.words = {"tar", "-tf", archive}})))
        if (starts(name, "/") || one_of("..", split(name, '/')))
            fail("unsafe archive member: " + name);
    run({.words = {"tar", "--no-same-owner", "--no-same-permissions", "-xf", archive, "-C", folder}});
    const Words names = names_in(folder);
    if (names.size() != 1 || is_link(folder / names[0]) || !is_folder(folder / names[0]))
        fail(archive.string() + ": expected one top-level directory, found " + join(names, ", "));
    const Path top = folder / names[0];
    for (const Path &path : everything_in(top)) {
        const mode_t type = information(path).st_mode & S_IFMT;
        if (type != S_IFREG && type != S_IFDIR && type != S_IFLNK)
            fail("special file in archive: " + path_below(path, folder));
    }
    check_links(top);
    return top;
}

} // namespace

int install_prebuilt_command(const Words &words)
{
    ::umask(022);
    Options options(words, "Usage: openwave-tool install-prebuilt --manifest FILE --id NAME --prebuilt-root FOLDER --cache FOLDER [--triple TRIPLE]\n"
                           "           [--target PROCESSOR] [--version VERSION] [--expect-dir FOLDER] [--offline] [--stamp FILE]\n"
                           "           [--host-os NAME] [--host-arch NAME]\n"
                           "Installs the pinned version of a compiler, if it isn't there yet.");
    const Choice choice(options);
    const Path cache = options.needed("--cache");
    const std::string target = options.value("--target"), version = options.value("--version"), expected = options.value("--expect-dir"),
                      stamp = options.value("--stamp");
    const bool offline = options.flag("--offline") || variable("OPENWAVE_PREBUILT_OFFLINE") == "1";
    options.rest(0, 0);
    const Json &artifact = choice.artifact(target);
    const std::string name = choice.id + ' ' + choice.version(), sum = artifact.word("sha256"), url = artifact.word("url");
    if (!version.empty() && version != choice.version())
        fail(choice.id + " is pinned to " + choice.version() + ", not " + version + "; change the manifest deliberately to upgrade");
    const Path place = choice.place();
    if (!expected.empty() && real(expected) != real(place))
        fail(choice.id + " installs to " + place.string() + ", but the build expects " + expected
             + "; openwave_sdk cannot point elsewhere while openwave_llvm_mode is \"prebuilt\"");
    if (installed(place, sum)) {
        say(name + " present: " + place.string());
    } else {
        if (fs::exists(place))
            fail(place.string() + " exists but is not the pinned " + name + " (" + sum + "); move it away or remove it deliberately");
        const Path archive = cache / choice.filled(artifact.word("cache_name", Path(url).filename()));
        if (!is_file(archive) || sha256_of_file(archive) != sum) {
            if (offline)
                fail(name + " for " + host_of(artifact) + " is not installed at " + place.string()
                     + " and offline mode is set; place the archive from " + url + " at " + archive.string());
            say("downloading " + url);
            download(url, sum, archive);
        }
        make_folders(place.parent_path());
        const TemporaryFolder work(".install.", place.parent_path());
        const Path tree = unpack(archive, work.path);
        Json programs = Json::object();
        Words names = choice.toolchain->words("required_binaries");
        for (const std::string &each : choice.toolchain->words("optional_binaries"))
            names.push_back(each);
        for (const std::string &each : names)
            if (is_file(tree / "bin" / each))
                programs[each] = sha256_of_file(tree / "bin" / each);
        write(tree / record_file, Json::object({{"id", choice.id}, {"version", choice.version()}, {"host", host_of(artifact)}, {"url", url},
                                                {"archive_sha256", sum}, {"binaries", programs}}).dump(2, true) + '\n');
        write(tree / sum_file, sum + '\n');
        fs::rename(tree, place);
        say("installed " + name + ": " + place.string());
    }
    if (!stamp.empty())
        write_if_changed(stamp, place.string() + '\n');
    return 0;
}

int prebuilt_path_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool prebuilt-path --manifest FILE --id NAME --prebuilt-root FOLDER [--triple TRIPLE]\n"
                           "           [--host-os NAME] [--host-arch NAME]\n"
                           "Prints the folder that install-prebuilt uses.");
    const Choice choice(options);
    options.rest(0, 0);
    say(choice.place());
    return 0;
}

namespace {

class KernelCompiler {
public:
    KernelCompiler(const Choice &choice, const Path &folder) : choice(choice), artifact(choice.artifact()), folder(folder) {}

    void check_files(const Words &forbidden)
    {
        if (!installed(folder, artifact.word("sha256")))
            problem(folder.string() + " is not the pinned " + choice.id + ' ' + choice.version() + " (archive digest " + artifact.word("sha256") + ")");
        for (const std::string &each : forbidden)
            if (!each.empty() && (below(folder, real(each)) || below(real(each), folder)))
                problem(folder.string() + " overlaps the userspace toolchain path " + real(each).string());
        Words missing;
        for (const std::string &name : choice.toolchain->words("required_binaries")) {
            const Path program = folder / "bin" / name;
            if (!is_file(program))
                missing.push_back(name);
            else if (!below(real(program), folder))
                problem(program.string() + " resolves outside " + folder.string());
        }
        if (!missing.empty())
            problem("required tools missing from " + (folder / "bin").string() + ": " + join(missing, ", "));
        if (!is_file(folder / record_file)) {
            problem((folder / record_file).string() + " is missing; reinstall the toolchain");
            return;
        }
        record = Json::parse(read(folder / record_file));
        if (const Json *programs = record.find("binaries"))
            for (const auto &[name, sum] : programs->members)
                if (!is_file(folder / "bin" / name) || sha256_of_file(folder / "bin" / name) != sum.text)
                    problem((folder / "bin" / name).string() + " does not match the digest recorded at installation");
    }

    void check_clang()
    {
        const Path clang = folder / "bin/clang";
        if (!is_file(clang))
            return;
        const int machine = elf_machine(clang);
        if (machine != processor_named(choice.processor)->machine) {
            problem(clang.string() + " is not a " + choice.processor + " executable (ELF machine " + std::to_string(machine) + ")");
            return;
        }
        const Said version = start({clang, "--version"});
        const std::string first = cut(strip(version.output), "\n").first;
        if (version.code || !has(first, choice.version()))
            problem(clang.string() + " reports \"" + (first.empty() ? strip(version.errors) : first) + "\", expected version " + choice.version());
        lines_.push_back(first);
        const Said resources = start({clang, "-print-resource-dir"});
        if (resources.code || !below(real(strip(resources.output)), folder))
            problem(clang.string() + " uses the resource directory " + strip(resources.output) + ", outside " + folder.string());
        const Said effective = start({clang, "-print-effective-triple"});
        if (effective.code || has(effective.output, "openwave"))
            problem(clang.string() + " defaults to the OpenWave triple " + strip(effective.output));
        Words backends;
        for (const std::string &line : lines(start({clang, "--print-targets"}).output))
            if (has(line, " - "))
                backends.push_back(fields(line)[0]);
        std::sort(backends.begin(), backends.end());
        const TemporaryFolder work;
        write(work.path / "probe.c", "int kernel_llvm_probe;\n");
        for (const std::string &name : artifact.words("targets")) {
            const Processor *processor = processor_named(name);
            if (!processor)
                fail("unknown target " + name);
            if (!one_of(processor->backend, backends)) {
                problem(clang.string() + " was built without the " + processor->backend + " backend (registered: " + join(backends, ", ") + ")");
                continue;
            }
            const Said probe = start({clang, std::string("--target=") + processor->triple, "-nostdinc", "-c", work.path / "probe.c", "-o", "/dev/null"});
            if (probe.code)
                problem(clang.string() + " cannot generate " + name + " code: " + strip(probe.errors).substr(0, 200));
        }
        lines_.push_back("backends " + join(backends, " "));
    }

    void check_linker()
    {
        const Path linker = folder / "bin/ld.lld";
        if (!is_file(linker))
            return;
        const Said version = start({linker, "--version"});
        if (version.code)
            problem(linker.string() + " does not run: " + strip(version.errors));
        else
            lines_.push_back(cut(strip(version.output), "\n").first);
    }

    // What was found, for the stamp, and the files that it depends on
    std::pair<std::string, Words> result() const
    {
        if (!problems.empty())
            fail("kernel-llvm verification failed:\n  " + join(problems, "\n  "));
        std::string text = choice.id + ' ' + choice.version() + "\nhost " + choice.system + '-' + choice.processor + "\narchive "
            + artifact.word("sha256") + '\n' + join(lines_, "\n") + '\n';
        Words files;
        for (const std::string &name : choice.toolchain->words("required_binaries")) {
            text += name + ' ' + record.find("binaries")->word(name) + '\n';
            files.push_back(folder / "bin" / name);
        }
        files.insert(files.end(), {folder / sum_file, folder / record_file});
        return {text, files};
    }

private:
    void problem(const std::string &text) { problems.push_back(text); }

    Said start(const Words &words) const
    {
        return ask({.words = words,
                    .with = {{"PATH", (folder / "bin").string() + ":/usr/bin:/bin"}, {"LC_ALL", "C"}},
                    .without = {"CC", "CXX", "AR", "AS", "LD", "NM", "RANLIB", "STRIP", "CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "CPATH",
                                "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "LIBRARY_PATH", "COMPILER_PATH", "LD_LIBRARY_PATH",
                                "LD_PRELOAD", "SDKROOT", "LLVM"}});
    }

    const Choice &choice;
    const Json &artifact;
    const Path folder;
    Json record;
    Words problems, lines_;
};

} // namespace

int verify_kernel_compiler_command(const Words &words)
{
    Options options(words, "Usage: openwave-tool verify-kernel-compiler --manifest FILE --id NAME --prebuilt-root FOLDER --stamp FILE --depfile FILE\n"
                           "           [--dir FOLDER] [--forbid FOLDER]... [--host-os NAME] [--host-arch NAME]\n"
                           "Checks that the kernel's compiler is the pinned one, unchanged, and has nothing to do with the phone's.");
    const Choice choice(options);
    const std::string given = options.value("--dir"), stamp = options.needed("--stamp"), depfile = options.needed("--depfile");
    const Words forbidden = options.values("--forbid");
    options.rest(0, 0);
    const Path folder = real(given.empty() ? choice.place() : Path(given));
    KernelCompiler compiler(choice, folder);
    if (!is_folder(folder))
        fail(choice.id + ' ' + choice.version() + " is not installed at " + folder.string() + "; run the prebuilt install target");
    compiler.check_files(forbidden);
    compiler.check_clang();
    compiler.check_linker();
    const auto [text, files] = compiler.result();
    const bool changed = write_if_changed(stamp, text);
    write_depfile(depfile, stamp, files);
    say(choice.id + ' ' + choice.version() + ": " + (changed ? "verified" : "unchanged"));
    return 0;
}
