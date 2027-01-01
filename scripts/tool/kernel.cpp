// kernel: the steps of building Linux. Each leaves a stamp for Ninja and a log.
#include "base.h"
#include "digest.h"
#include "json.h"

#include <algorithm>
#include <cstdio>
#include <set>

#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Processor {
    std::string name, folder, image;                                           // FOLDER is the one below arch/
    size_t magic_at;
    std::string magic;
};
const Processor processors[] = {{"x86_64", "x86", "bzImage", 0x202, "HdrS"}, {"aarch64", "arm64", "Image", 0x38, "ARMd"}};

const Words needed_features = {"SMP", "UNIX", "SYSVIPC", "IPC_NS", "USER_NS", "PID_NS", "NET_NS", "CGROUPS", "SECCOMP_FILTER", "SECURITY_SELINUX",
                               "SECURITY_LANDLOCK", "CFG80211", "MAC80211", "RFKILL", "RT2800USB", "INPUT_EVDEV", "VIRTIO_INPUT", "VIRTIO_NET",
                               "VIRTIO_PCI", "SOUND", "SND", "SND_VIRTIO"};
const std::pair<const char *, const char *> compressors[] = {{"KERNEL_GZIP", "gzip"}, {"KERNEL_BZIP2", "bzip2"}, {"KERNEL_LZMA", "lzma"},
                                                             {"KERNEL_XZ", "xz"}, {"KERNEL_LZO", "lzop"}, {"KERNEL_LZ4", "lz4"},
                                                             {"KERNEL_ZSTD", "zstd"}};
const char *const system_path = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";

using Settings = std::map<std::string, std::string>;

// The options of a .config, without CONFIG_. One that isn't set is "n".
Settings settings_in(const std::string &text)
{
    const auto is_name = [](const std::string &name) {
        return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
    };
    Settings settings;
    for (const std::string &each : lines(text)) {
        const std::string line = strip(each);
        if (starts(line, "CONFIG_") && has(line, "=")) {
            const auto [name, value] = cut(line.substr(7), "=");
            if (is_name(name))
                settings[name] = value;
        } else if (starts(line, "# CONFIG_") && ends(line, " is not set")) {
            const std::string name = line.substr(9, line.size() - 9 - 11);
            if (is_name(name))
                settings[name] = "n";
        }
    }
    return settings;
}

bool installed(const std::string &program)
{
    for (const std::string &folder : split(system_path, ':'))
        if (is_file(Path(folder) / program) && may_run(Path(folder) / program))
            return true;
    return false;
}

void need_programs(const Words &names)
{
    Words missing;
    for (const std::string &name : names)
        if (!installed(name))
            missing.push_back(name);
    if (!missing.empty())
        fail("host tools missing: " + join(missing, ", "));
}

// What git prints, or nothing if it fails
std::optional<std::string> git(const Path &folder, const Words &words)
{
    Words all = {"git", "-C", folder};
    all.insert(all.end(), words.begin(), words.end());
    const Said said = ask({.words = all});
    return said.code ? std::nullopt : std::optional(strip(said.output, "\r\n"));
}

bool is_commit(const std::string &text, size_t length)
{
    return text.size() == length && text.find_first_not_of("0123456789abcdef") == text.npos;
}

std::string commit_of(const Path &source)
{
    const auto top = git(source, {"rev-parse", "--show-toplevel"});
    if (top && real(*top) == real(source))
        if (const auto commit = git(source, {"rev-parse", "HEAD"}); commit && is_commit(*commit, 40))
            return *commit;
    return "unversioned";
}

class Kernel {
public:
    explicit Kernel(Options &options)
        : options(options), source(real(options.needed("--source"))), build(options.value("--build")), llvm(options.value("--llvm-dir")),
          jobs(options.value("--jobs", "4")), config(options.value("--config")), patch_folder(options.value("--patch-dir")),
          own_version(options.value("--localversion")), commit_source(options.value("--commit-source")),
          requirements(options.value("--requirements")), report(options.value("--report")), modules_folder(options.value("--modules-dir")),
          install_folder(options.value("--install-dir")), log(options.value("--log")), stamp(options.needed("--stamp")),
          depfile(options.value("--depfile")), fragments(options.values("--fragment")), patches(options.values("--patch")),
          stream(options.flag("--stream")), verbose(options.flag("--verbose"))
    {
        const std::string wanted = options.needed("--arch");
        options.rest(0, 0);
        for (const Processor &each : processors)
            if (each.name == wanted)
                processor = &each;
        if (!processor)
            fail("unsupported architecture '" + wanted + "', supported: x86_64, aarch64");
        if (!build.empty())
            build = real(build);
    }

    void patch()
    {
        check_patch_list();
        std::set<std::string> explained;
        size_t already = 0;
        for (const std::string &given : patches) {
            const std::string file = real(given), name = Path(given).filename();
            // In another Git folder, "git apply" would put that folder's name in front of the files.
            const Said numbers = ask({.words = {"git", "-C", source, "apply", "--numstat", file}});
            if (numbers.code)
                fail("cannot read patch " + file + ": " + strip(numbers.errors));
            for (const std::string &line : lines(numbers.output))
                if (const Words parts = split(line, '\t'); parts.size() > 2)
                    explained.insert(parts[2]);
            if (ask({.words = {"git", "-C", source, "apply", "--reverse", "--check", file}}).code == 0) {
                ++already;
                continue;
            }
            for (const bool only_check : {true, false}) {
                Words words = {"git", "-C", source, "apply"};
                if (only_check)
                    words.push_back("--check");
                words.push_back(file);
                if (const Said said = ask({.words = words}); said.code)
                    fail(name + (only_check ? " does not apply to the kernel source: " : " failed to apply: ") + strip(said.errors));
            }
        }
        if (const auto top = git(source, {"rev-parse", "--show-toplevel"}); top && real(*top) == source) {
            const auto state = git(source, {"status", "--porcelain", "--untracked-files=no"});
            if (!state)
                fail("cannot read the kernel source status");
            Words strange;
            for (const std::string &line : lines(*state))
                if (const std::string file = line.size() > 3 ? line.substr(3) : std::string(); !file.empty() && !explained.count(file))
                    strange.push_back(file);
            std::sort(strange.begin(), strange.end());
            strange.resize(std::min<size_t>(strange.size(), 10));
            if (!strange.empty())
                fail("the kernel source has changes that no declared patch explains: " + join(strange, ", "));
        }
        Json sums = Json::object();
        for (const std::string &file : patches)
            sums[Path(file).filename()] = sha256_of_file(file);
        save(stamp, Json::object({{"schema", 1}, {"source", commit_of(source)}, {"patches", sums}}));
        say("kernel: " + std::to_string(patches.size()) + " patch(es) in place (" + std::to_string(already) + " already applied)");
    }

    void configure()
    {
        need_compiler();
        need_programs({"make", "bc", "flex", "bison", "perl", "openssl"});
        make_folders(need(build, "--build"));
        Json inputs = Json::object();
        for (const auto &[name, sum] : input_sums())
            inputs[name] = sum;
        const auto [compiler, archive] = compiler_version();
        inputs["arch"] = processor->name;
        inputs["compiler"] = compiler + '|' + archive;
        inputs["localversion"] = version_suffix();
        inputs["source"] = commit_of(source);
        const Json state = Json::object({{"schema", 1}, {"inputs", inputs}});

        std::string wanted = read(config);
        for (const std::string &fragment : fragments)
            wanted += (ends(wanted, "\n") ? "" : "\n") + read(fragment);
        const Path file = build / ".config", state_file = build / "openwave-config.json";
        const bool fresh = !is_file(file) || !is_file(state_file) || !(Json::parse(read(state_file)) == state);
        if (fresh) {
            write(file, wanted);
            start("olddefconfig", make({"olddefconfig"}));
            save(state_file, state);
        }
        const std::string text = read(file);
        const Settings found = settings_in(text), asked = settings_in(wanted);
        check_result(text);
        std::string compressor;
        for (const auto &[name, program] : compressors)
            if (const auto setting = found.find(name); compressor.empty() && setting != found.end() && setting->second == "y")
                compressor = program;
        if (!compressor.empty())
            need_programs({compressor});

        const auto value_of = [&](const std::string &name, const std::string &otherwise) {
            const auto setting = found.find(name);
            return setting == found.end() ? otherwise : setting->second;
        };
        Json changed = Json::list();
        Words lost;
        for (const auto &[name, value] : asked) {
            if (value == "n" || value_of(name, "n") == value)
                continue;
            const std::string result = value_of(name, "absent");
            changed.items.push_back(Json::object({{"name", name}, {"requested", value}, {"result", result}}));
            // The compiler decides about these, not the configuration.
            const Words of_compiler = {"CC_", "CLANG_", "AS_", "LD_", "LLD_", "WARN_CONTEXT", "NR_CPUS", "GCC_"};
            if (one_of(value, {"y", "m"}) && one_of(result, {"n", "absent"})
                && std::none_of(of_compiler.begin(), of_compiler.end(), [&](const std::string &start) { return starts(name, start); }))
                lost.push_back(name);
        }
        if (!report.empty())
            save(report, Json::object({{"schema", 1}, {"arch", processor->name}, {"kbuild_arch", processor->folder}, {"compiler", compiler},
                                       {"compiler_archive_sha256", archive}, {"localversion", version_suffix()},
                                       {"identity", version_suffix().substr(1)}, {"pahole", installed("pahole")},
                                       {"compressor", compressor.empty() ? Json() : Json(compressor)}, {"changed_by_olddefconfig", changed},
                                       {"inputs", inputs}}));
        save(stamp, state);
        say("kernel: configured for " + processor->name + " with " + compiler + (fresh ? " (rewrote .config)" : " (config unchanged)"));
        if (!lost.empty()) {
            const bool more = lost.size() > 12;
            lost.resize(std::min<size_t>(lost.size(), 12));
            say("kernel: requested but not enabled after olddefconfig: " + join(lost, ", ") + (more ? " ..." : ""));
        }
    }

    void compile()
    {
        if (!is_file(need(build, "--build") / ".config"))
            fail("no .config in the build directory, run configure first");
        start(processor->image, make({processor->image}));
        const std::string release = read_release();
        const Path image = checked_image();
        const std::string sum = sha256_of_file(image), size = std::to_string(information(image).st_size);
        Json bytes = Json(information(image).st_size);
        const Json record = Json::object({{"schema", 1}, {"arch", processor->name}, {"release", release}, {"image", path_below(image, build)},
                                          {"image_sha256", sum}, {"image_bytes", bytes}, {"compiler", compiler_version().first},
                                          {"config_sha256", sha256_of_file(build / ".config")}});
        save(build / "openwave-kernel.json", record);
        save(stamp, record);
        list_inputs();
        say("kernel: built " + release + " (" + processor->image + ", " + size + " bytes, sha256 " + sum.substr(0, 12) + ")");
    }

    void modules()
    {
        need(build, "--build");
        need_programs({"depmod"});
        start("modules", make({"modules"}));
        const std::string release = read_release();
        const Path to = real(need(modules_folder, "--modules-dir"));
        make_folders(to.parent_path());
        const TemporaryFolder work(to.filename().string() + '.', to.parent_path());
        start("modules_install", make({"INSTALL_MOD_PATH=" + work.path.string(), "INSTALL_MOD_STRIP=1", "modules_install"}));
        const Path tree = work.path / "lib/modules" / release;
        if (!is_file(tree / "modules.dep"))
            fail("modules_install produced no modules.dep for " + release);
        for (const char *link : {"build", "source"})
            if (is_link(tree / link))
                remove_file(tree / link);
        long count = 0;
        for (const Path &path : everything_in(tree)) {
            const std::string name = path.filename();
            count += ends(name, ".ko") || ends(Path(name).stem().string(), ".ko");
        }
        put_in_place(work.path, to);
        save(stamp, Json::object({{"schema", 1}, {"release", release}, {"modules", count}, {"path", "lib/modules/" + release}}));
        list_inputs();
        say("kernel: installed " + std::to_string(count) + " module(s) for " + release);
    }

    void install()
    {
        need(build, "--build");
        const Path to = real(need(install_folder, "--install-dir"));
        const std::string release = read_release();
        const Path image = checked_image();
        make_folders(to.parent_path());
        const TemporaryFolder work(to.filename().string() + '.', to.parent_path());
        Json sums = Json::object();
        for (const auto &[from, name] : {std::pair{image, processor->image}, {build / "System.map", "System.map"}, {build / ".config", "config"}}) {
            if (!is_file(from))
                fail("missing kernel artifact: " + from.string());
            write(work.path / name, read(from));
            sums[name] = sha256_of_file(work.path / name);
        }
        write(work.path / "kernel.release", release + '\n');
        sums["kernel.release"] = sha256_of_file(work.path / "kernel.release");
        const Json record = Json::object({{"schema", 1}, {"arch", processor->name}, {"release", release},
                                          {"compiler", compiler_version().first}, {"files", sums}});
        write(work.path / "manifest.json", record.dump(2, true) + '\n');
        put_in_place(work.path, to);
        save(stamp, record);
        say("kernel: installed " + release + " to " + to.string());
    }

private:
    const Path &need(const Path &given, const std::string &option) const
    {
        if (given.empty())
            options.refuse(option + " is missing");
        return given;
    }

    static void save(const Path &file, const Json &record) { write_if_changed(file, record.dump(2, true) + '\n'); }

    static void put_in_place(const Path &made, const Path &to)
    {
        set_mode(made, 0755);
        remove_tree(to);
        fs::rename(made, to);
    }

    void check_patch_list() const
    {
        if (patch_folder.empty())
            return;
        std::set<Path> there, declared;
        for (const Path &file : files_like(patch_folder, "*.patch"))
            there.insert(real(file));
        for (const std::string &file : patches)
            declared.insert(real(file));
        Words unknown, missing;
        for (const Path &file : there)
            if (!declared.count(file))
                unknown.push_back(file.filename());
        for (const Path &file : declared)
            if (!there.count(file))
                missing.push_back(file.filename());
        if (!unknown.empty())
            fail("patches in " + patch_folder.string() + " are not declared in the build: " + join(unknown, ", "));
        if (!missing.empty())
            fail("declared patches do not exist: " + join(missing, ", "));
    }

    void need_compiler() const
    {
        need(llvm, "--llvm-dir");
        Words missing;
        for (const char *name : {"clang", "ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy", "llvm-objdump", "llvm-readelf", "llvm-strip"})
            if (!is_file(real(llvm) / "bin" / name))
                missing.push_back(name);
        if (!missing.empty())
            fail("kernel-llvm at " + (real(llvm) / "bin").string() + " lacks: " + join(missing, ", "));
    }

    // Nothing else from outside gets into the build, so that it is the same everywhere.
    std::map<std::string, std::string> environment() const
    {
        need_compiler();
        std::map<std::string, std::string> with = {{"PATH", (real(llvm) / "bin").string() + ':' + system_path}, {"HOME", variable("HOME", "/")},
                                                   {"LC_ALL", "C"}, {"KBUILD_BUILD_USER", "build"}, {"KBUILD_BUILD_HOST", "openwave"},
                                                   {"KCONFIG_CONFIG", ".config"}};
        if (!variable("TMPDIR").empty())
            with["TMPDIR"] = variable("TMPDIR");
        return with;
    }

    // Its first line, and the checksum of the archive that it came in
    std::pair<std::string, std::string> compiler_version() const
    {
        const Said said = ask({.words = {real(llvm) / "bin/clang", "--version"}, .with = environment(), .only_with = true});
        if (said.code)
            fail("kernel-llvm clang does not run: " + strip(said.errors));
        const Path sum = llvm / ".archive-sha256";
        return {cut(strip(said.output), "\n").first, is_file(sum) ? strip(read(sum)) : std::string()};
    }

    std::map<std::string, std::string> input_sums() const
    {
        need(config, "--config");
        std::map<std::string, std::string> sums = {{"config", sha256_of_file(config)}};
        for (size_t i = 0; i < fragments.size(); ++i)
            sums["fragment" + std::to_string(i) + ':' + Path(fragments[i]).filename().string()] = sha256_of_file(fragments[i]);
        for (const std::string &file : patches)
            sums["patch:" + Path(file).filename().string()] = sha256_of_file(file);
        return sums;
    }

    // The end of the kernel's version: the one that was given, OpenWave's commit, or a name made from all inputs
    std::string version_suffix() const
    {
        if (!own_version.empty()) {
            const auto fits = [](unsigned char c) { return std::isalnum(c) || one_of(std::string(1, char(c)), {".", "_", "+", "-"}); };
            if (own_version.size() < 2 || own_version[0] != '-' || !std::all_of(own_version.begin(), own_version.end(), fits))
                fail("invalid --localversion '" + own_version + "'");
            return own_version;
        }
        if (!commit_source.empty())
            if (const auto commit = git(commit_source, {"rev-parse", "--short=12", "HEAD"}); commit && is_commit(*commit, 12))
                return '-' + *commit;
        auto sums = input_sums();
        const auto [compiler, archive] = compiler_version();
        sums["source"] = commit_of(source);
        sums["arch"] = processor->name;
        sums["compiler"] = compiler + '|' + archive;
        std::string text;
        for (const auto &[name, sum] : sums)
            text += name + '=' + sum + '\n';
        return '-' + sha256(text).substr(0, 12);
    }

    Words make(const Words &more) const
    {
        Words words = {"make", "-C", source, "O=" + build.string(), "ARCH=" + processor->folder, "LLVM=" + (real(llvm) / "bin").string() + '/',
                       "LOCALVERSION=" + version_suffix(), "-j" + jobs};
        if (verbose)
            words.push_back("V=1");
        words.insert(words.end(), more.begin(), more.end());
        return words;
    }

    void start(const std::string &step, const Words &words) const
    {
        const auto with = environment();
        std::string command = "+";
        for (const std::string &word : words)
            command += ' ' + quoted(word);
        std::string head = "# openwave kernel step: " + step + "\n# cwd: " + fs::current_path().string() + '\n';
        for (const char *name : {"PATH", "LC_ALL", "KBUILD_BUILD_USER", "KBUILD_BUILD_HOST", "KCONFIG_CONFIG"})
            head += std::string("# env: ") + name + '=' + with.at(name) + '\n';
        FILE *file = nullptr;
        if (!log.empty()) {
            make_folders(log.parent_path());
            file = std::fopen(log.c_str(), "we");
            if (!file)
                fail("Cannot write " + log.string());
            std::fputs((head + command + '\n').c_str(), file);
        }
        if (stream)
            say(command);
        const int code = follow({.words = words, .with = with, .only_with = true}, [&](std::string_view text) {
            if (file)
                std::fwrite(text.data(), 1, text.size(), file);
            if (stream) {
                std::fwrite(text.data(), 1, text.size(), stdout);
                std::fflush(stdout);
            }
        });
        if (file)
            std::fclose(file);
        if (!code)
            return;
        if (file && !stream) {
            const Words all = lines(read(log));
            for (size_t i = all.size() > 60 ? all.size() - 60 : 0; i < all.size(); ++i)
                std::fprintf(stderr, "%s\n", all[i].c_str());
        }
        fail(step + " failed with status " + std::to_string(code) + (file ? ", full log: " + log.string() : ""));
    }

    void check_result(const std::string &text) const
    {
        const Words found = lines(text);
        const std::set<std::string> there(found.begin(), found.end());
        Words missing;
        for (const std::string &name : needed_features)
            if (!there.count("CONFIG_" + name + "=y"))
                missing.push_back("CONFIG_" + name + "=y");
        if (!missing.empty())
            fail("missing required kernel feature(s): " + join(missing, ", "));
        for (const std::string &fragment : fragments)
            for (const std::string &line : lines(read(fragment)))
                if (starts(line, "CONFIG_") && !there.count(line))
                    fail("kernel fragment option was not applied: " + line);
        if (!requirements.empty())
            for (const std::string &line : lines(read(requirements)))
                if (starts(line, "CONFIG_") && !there.count(line))
                    fail("missing kernel requirement: " + line);
    }

    std::string read_release() const
    {
        const Said said = ask({.words = make({"-s", "--no-print-directory", "kernelrelease"}), .with = environment(), .only_with = true});
        const std::string release = strip(said.output);
        if (said.code)
            fail("kernelrelease failed: " + (said.errors.empty() ? release : strip(said.errors)));
        const Path recorded = build / "include/config/kernel.release";
        if (!is_file(recorded) || strip(read(recorded)) != release)
            fail("kernel release '" + release + "' does not match " + recorded.string());
        const std::string end = strip(settings_in(read(build / ".config"))["LOCALVERSION"], "\"") + version_suffix();
        if (!ends(release, end))
            fail("unexpected kernel release '" + release + "', expected it to end with '" + end + "'");
        return release;
    }

    Path checked_image() const
    {
        const Path image = build / "arch" / processor->folder / "boot" / processor->image;
        if (!is_file(image) || fs::file_size(image) == 0)
            fail("kernel image was not produced: " + image.string());
        if (!ends(beginning(image, processor->magic_at + processor->magic.size()), processor->magic))
            fail(processor->image + " does not look like a " + processor->name + " boot image");
        return image;
    }

    // All of the source that this build can use
    void list_inputs() const
    {
        if (depfile.empty())
            return;
        Words files;
        walk(source, false, [&](const Path &folder, Words &folders, Words &names) {
            const std::string here = path_below(folder, source);
            std::erase_if(folders, [&](const std::string &name) {
                return name == ".git" || (here == "." && one_of(name, {"Documentation", "LICENSES", "samples"}))
                    || (here == "arch" && name != processor->folder) || (here == "tools" && name == "testing");
            });
            for (const std::string &name : names)
                if (name != ".git" && fs::exists(folder / name))
                    files.push_back(folder / name);
        });
        std::sort(files.begin(), files.end());
        files.push_back(real(config));
        for (const Words *more : {&fragments, &patches})
            for (const std::string &file : *more)
                files.push_back(real(file));
        write_depfile(depfile, stamp, files);
    }

    const Options &options;
    const Path source;
    Path build;
    const Path llvm;
    const std::string jobs;
    const Path config, patch_folder;
    const std::string own_version, commit_source, requirements;
    const Path report, modules_folder, install_folder, log;
    const std::string stamp;
    const Path depfile;
    const Words fragments, patches;
    const bool stream, verbose;
    const Processor *processor = nullptr;
};

} // namespace

int kernel_command(const Words &words)
{
    ::umask(022);
    const std::string step = words.empty() || starts(words[0], "-") ? std::string() : words[0];
    Options options(step.empty() ? words : Words(words.begin() + 1, words.end()),
                    "Usage: openwave-tool kernel STEP --source FOLDER --build FOLDER --arch NAME --llvm-dir FOLDER --stamp FILE [MORE OPTIONS]\n"
                    "STEP is patch, configure, build, modules or install. build/kernel/BUILD.gn starts these and has all the options.");
    if (!one_of(step, {"patch", "configure", "build", "modules", "install"}))
        options.refuse("There is no step " + (step.empty() ? "given" : step));
    Kernel kernel(options);
    if (step == "patch")
        kernel.patch();
    else if (step == "configure")
        kernel.configure();
    else if (step == "build")
        kernel.compile();
    else if (step == "modules")
        kernel.modules();
    else
        kernel.install();
    return 0;
}
