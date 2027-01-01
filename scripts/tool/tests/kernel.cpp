// Tests for kernel.cpp. Their kernel is a makefile that writes a few small files.
#include "../digest.h"
#include "../json.h"
#include "check.h"

namespace {

const char *const makefile = R"make(
O ?= .
MODE := $(shell cat mode 2>/dev/null)
CHOSEN := $(shell sed -n 's/^CONFIG_LOCALVERSION="\(.*\)"/\1/p' $(O)/.config 2>/dev/null)
RELEASE := 1.2.3$(CHOSEN)$(LOCALVERSION)
WRITTEN := $(if $(filter wrongrelease,$(MODE)),9.9.9,$(RELEASE))

olddefconfig:
	@grep -v DROPME $(O)/.config > $(O)/.config.new; mv $(O)/.config.new $(O)/.config

kernelrelease:
	@echo $(RELEASE)

bzImage:
	@echo toy-compile-line
	@echo verbose-level=$(V)
	@$(if $(filter broken,$(MODE)),echo boom; exit 3)
	@mkdir -p $(O)/arch/x86/boot $(O)/include/config
	@head -c 514 /dev/zero > $(O)/arch/x86/boot/bzImage
	@printf '$(if $(filter badmagic,$(MODE)),XXXX,HdrS)' >> $(O)/arch/x86/boot/bzImage
	@echo $(WRITTEN) > $(O)/include/config/kernel.release
	@echo map > $(O)/System.map

Image:
	@mkdir -p $(O)/arch/arm64/boot $(O)/include/config
	@head -c 56 /dev/zero > $(O)/arch/arm64/boot/Image
	@printf 'ARMd' >> $(O)/arch/arm64/boot/Image
	@echo $(WRITTEN) > $(O)/include/config/kernel.release
	@echo map > $(O)/System.map

modules:
	@mkdir -p $(O)/m
	@echo ko > $(O)/m/a.ko

modules_install:
	@mkdir -p $(INSTALL_MOD_PATH)/lib/modules/$(RELEASE)/kernel
	@cp $(O)/m/a.ko $(INSTALL_MOD_PATH)/lib/modules/$(RELEASE)/kernel/a.ko
	@echo dep > $(INSTALL_MOD_PATH)/lib/modules/$(RELEASE)/modules.dep
	@ln -s /nowhere $(INSTALL_MOD_PATH)/lib/modules/$(RELEASE)/build
	@ln -s /nowhere $(INSTALL_MOD_PATH)/lib/modules/$(RELEASE)/source
)make";
const std::string before = "int value = 1;\n", after = "int value = 2;\n";

struct Toy {
    TemporaryFolder folder;
    const Path source = folder.path / "linux", work = folder.path / "work", llvm = folder.path / "llvm", config = folder.path / "kernel.config",
               patches = folder.path / "patches", patch = patches / "0001-change.patch", depfile = work / "kernel.d";
    const Path image = work / "build/arch/x86/boot/bzImage";

    Toy()
    {
        needs({"make", "git", "bc", "flex", "bison", "perl", "openssl", "gzip", "depmod"});
        for (const char *name : {"file.c", "other.c", "Documentation/doc.txt", "arch/x86/x.c", "arch/arm64/y.c", "tools/testing/t.c", "tools/objtool/o.c"})
            put(source / name, before);
        put(source / "Makefile", makefile);
        git({"init", "-q"});
        commit("base");
        put(patch, "--- a/file.c\n+++ b/file.c\n@@ -1 +1 @@\n-" + before + "+" + after);
        for (const char *name : {"clang", "ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy", "llvm-objdump", "llvm-readelf", "llvm-strip"})
            put(llvm / "bin" / name, "#!/bin/sh\necho 'fake clang version 21.1.8'\n", 0755);
        put(llvm / ".archive-sha256", std::string(64, 'a') + "\n");
        std::string text;
        for (const char *name : {"SMP", "UNIX", "SYSVIPC", "IPC_NS", "USER_NS", "PID_NS", "NET_NS", "CGROUPS", "SECCOMP_FILTER", "SECURITY_SELINUX",
                                 "SECURITY_LANDLOCK", "CFG80211", "MAC80211", "RFKILL", "RT2800USB", "INPUT_EVDEV", "VIRTIO_INPUT", "VIRTIO_NET",
                                 "VIRTIO_PCI", "SOUND", "SND", "SND_VIRTIO", "KERNEL_GZIP", "DROPME"})
            text += std::string("CONFIG_") + name + "=y\n";
        put(config, text + "CONFIG_LOCALVERSION=\"-openwave\"\n# CONFIG_OFF is not set\n");
    }

    std::string git(const Words &more) const
    {
        Words words = {"git", "-C", source, "-c", "user.name=test", "-c", "user.email=test@example.invalid"};
        words.insert(words.end(), more.begin(), more.end());
        return strip(answer({.words = words}));
    }

    void commit(const std::string &message) const
    {
        git({"add", "-A"});
        git({"commit", "-q", "-m", message});
    }

    void mode(const std::string &text) const { put(source / "mode", text); }
    void add_to_config(const std::string &line) const { write(config, read(config) + line + "\n"); }

    Said start(const std::string &step, const Words &more = {}, const std::string &arch = "x86_64") const
    {
        Words words = {"kernel", step, "--source=" + source.string(), "--build=" + (work / "build").string(), "--arch=" + arch, "--llvm-dir=" + llvm.string(),
                       "--jobs=1", "--config=" + config.string(), "--stamp=" + stamp(step).string(), "--log=" + (work / "logs" / step).string() + ".log",
                       "--patch=" + patch.string(), "--patch-dir=" + patches.string()};
        words.insert(words.end(), more.begin(), more.end());
        return tool(words);
    }

    Said configure(Words more = {}, const std::string &arch = "x86_64") const
    {
        more.push_back("--report=" + (work / "report.json").string());
        return start("configure", more, arch);
    }

    void compile(const std::string &arch = "x86_64") const
    {
        WORKS(configure({}, arch));
        WORKS(start("build", {"--depfile=" + depfile.string()}, arch));
    }

    Path stamp(const std::string &step) const { return work / "stamps" / step; }
    Json report() const { return Json::parse(read(work / "report.json")); }
    Json record() const { return Json::parse(read(work / "build/openwave-kernel.json")); }
    std::string settings() const { return read(work / "build/.config"); }
    std::string log() const { return read(work / "logs/build.log"); }
};

} // namespace

TEST(kernel_patches_are_applied_once)
{
    const Toy toy;
    WORKS(toy.start("patch"));
    SAME(read(toy.source / "file.c"), after);
    const std::string stamp = read(toy.stamp("patch"));
    WORKS(toy.start("patch"));
    SAME(read(toy.source / "file.c"), after);
    SAME(read(toy.stamp("patch")), stamp);

    put(toy.source / "other.c", "int stray;\n");
    const Said said = toy.start("patch");
    REFUSES(said, "no declared patch explains");
    REFUSES(said, "other.c");
    put(toy.source / "file.c", "int value = 7;\n");
    REFUSES(toy.start("patch"), "does not apply");
    put(toy.patches / "0002-extra.patch");
    REFUSES(toy.start("patch"), "0002-extra.patch");
}

TEST(kernel_configuration_is_written_only_when_it_changes)
{
    const Toy toy;
    const Said first = toy.configure();
    WORKS(first);
    CHECK(has(toy.settings(), "CONFIG_SMP=y") && !has(toy.settings(), "DROPME"));
    CHECK(has(first.output, "not enabled after olddefconfig: DROPME"));
    SAME(toy.report().find("changed_by_olddefconfig")->items.at(0).word("name"), "DROPME");
    SAME(toy.report().word("compressor"), "gzip");

    const Path file = toy.work / "build/.config";
    const auto when = written(file);
    const Said again = toy.configure();
    WORKS(again);
    CHECK(has(again.output, "config unchanged"));
    CHECK(when == written(file));
    toy.add_to_config("CONFIG_NEWOPTION=y");
    WORKS(toy.configure());
    CHECK(has(toy.settings(), "CONFIG_NEWOPTION=y"));
}

TEST(kernel_configuration_has_to_have_what_openwave_needs)
{
    const Toy toy;
    const Path good = put(toy.folder.path / "good.config", "CONFIG_EXTRA=y\n"), bad = put(toy.folder.path / "bad.config", "CONFIG_DROPME=y\n");
    WORKS(toy.configure({"--fragment=" + good.string()}));
    CHECK(has(toy.settings(), "CONFIG_EXTRA=y"));
    REFUSES(toy.configure({"--fragment=" + bad.string()}), "was not applied: CONFIG_DROPME=y");
    const Path list = put(toy.folder.path / "requirements.txt", "# a comment\nCONFIG_NOT_THERE=y\n");
    REFUSES(toy.configure({"--requirements=" + list.string()}), "CONFIG_NOT_THERE=y");
    REFUSES(toy.configure({}, "riscv64"), "unsupported architecture");
    write(toy.config, replace(read(toy.config), "CONFIG_SMP=y\n", ""));
    REFUSES(toy.configure(), "CONFIG_SMP=y");
    remove_file(toy.llvm / "bin/ld.lld");
    REFUSES(toy.configure(), "ld.lld");
}

TEST(kernel_version_comes_from_the_commit_or_the_inputs)
{
    const Toy toy;
    WORKS(toy.configure());
    const std::string own = toy.report().word("identity");
    CHECK(own.size() == 12 && own.find_first_not_of("0123456789abcdef") == std::string::npos);
    SAME(toy.report().word("localversion"), "-" + own);
    remove_tree(toy.work / "build");
    WORKS(toy.configure({"--commit-source=" + toy.work.string()})); // not a git folder
    SAME(toy.report().word("identity"), own);
    toy.add_to_config("CONFIG_OTHER=y");
    WORKS(toy.configure());
    CHECK(toy.report().word("identity") != own);

    const std::string source = "--commit-source=" + toy.source.string(), commit = toy.git({"rev-parse", "--short=12", "HEAD"});
    WORKS(toy.configure({source}));
    SAME(toy.report().word("localversion"), "-" + commit);
    put(toy.source / "extra.c", "int extra;\n");
    toy.commit("extra");
    WORKS(toy.configure({source}));
    CHECK(toy.report().word("localversion") != "-" + commit);
    WORKS(toy.configure({source, "--localversion=-custom"}));
    SAME(toy.report().word("localversion"), "-custom");
    REFUSES(toy.configure({"--localversion=bad version"}), "invalid --localversion");
}

TEST(kernel_build_is_checked_and_written_down)
{
    const Toy toy;
    REFUSES(toy.start("build"), "run configure first");
    toy.compile();
    const Json record = toy.record();
    SAME(record.word("release"), "1.2.3-openwave-" + toy.report().word("identity"));
    SAME(record.word("image"), "arch/x86/boot/bzImage");
    SAME(record.word("arch"), "x86_64");
    const std::string depfile = read(toy.depfile);
    CHECK(starts(depfile, toy.stamp("build").string() + ":"));
    for (const char *wanted : {"/file.c", "arch/x86/x.c", "tools/objtool/o.c", "Makefile", "kernel.config", "0001-change.patch"})
        CHECK(has(depfile, wanted));
    for (const char *unwanted : {"Documentation/doc.txt", "arch/arm64/y.c", "tools/testing/t.c", "/.git/"})
        CHECK(!has(depfile, unwanted));

    toy.mode("badmagic");
    REFUSES(toy.start("build"), "does not look like");
    toy.mode("wrongrelease");
    REFUSES(toy.start("build"), "does not match");
}

TEST(kernel_build_for_arm64)
{
    const Toy toy;
    toy.compile("aarch64");
    SAME(toy.record().word("image"), "arch/arm64/boot/Image");
    CHECK(has(read(toy.depfile), "arch/arm64/y.c") && !has(read(toy.depfile), "arch/x86/x.c"));
}

TEST(kernel_build_output_goes_to_the_log_or_the_terminal)
{
    const Toy toy;
    WORKS(toy.configure());
    const Said quiet = toy.start("build", {"--verbose"});
    WORKS(quiet);
    CHECK(!has(quiet.output, "toy-compile-line"));
    CHECK(has(toy.log(), "toy-compile-line") && has(toy.log(), "verbose-level=1"));
    for (const std::string &line : lines(toy.log()))
        if (starts(line, "+ make"))
            CHECK(has(line, "LLVM=" + toy.llvm.string() + "/bin/") && has(line, "ARCH=x86") && has(line, "LOCALVERSION=-") && ends(line, " bzImage"));
    CHECK(has(toy.log(), "+ make") && has(toy.log(), "# env: PATH=") && !has(toy.log(), "HOME"));

    const Said open = toy.start("build", {"--stream"});
    WORKS(open);
    for (const char *part : {"toy-compile-line", "+ make -C"})
        CHECK(has(open.output, part) && has(toy.log(), part));
    CHECK(!has(toy.log(), "verbose-level=1"));

    toy.mode("broken");
    const Said failed_quietly = toy.start("build"), failed_openly = toy.start("build", {"--stream"});
    REFUSES(failed_quietly, "boom");
    REFUSES(failed_quietly, "failed with status");
    REFUSES(failed_openly, "failed with status");
    CHECK(has(failed_openly.output, "boom") && !has(failed_openly.errors, "boom"));
}

TEST(kernel_modules_replace_the_earlier_ones)
{
    const Toy toy;
    toy.compile();
    const Path to = toy.work / "modules";
    put(to / "stale/file");
    WORKS(toy.start("modules", {"--modules-dir=" + to.string()}));
    const Path tree = to / "lib/modules" / toy.record().word("release");
    CHECK(is_file(tree / "modules.dep") && is_file(tree / "kernel/a.ko"));
    CHECK(!present(tree / "build") && !present(tree / "source") && !present(to / "stale"));
}

TEST(kernel_install_has_checksums_and_keeps_the_last_good_one)
{
    const Toy toy;
    toy.compile();
    const Path to = toy.work / "install";
    WORKS(toy.start("install", {"--install-dir=" + to.string()}));
    const Json manifest = Json::parse(read(to / "manifest.json"));
    Words names;
    for (const auto &[name, sum] : manifest.find("files")->members) {
        SAME(sha256_of_file(to / name), sum.text);
        names.push_back(name);
    }
    SAME(sorted(names), (Words{"System.map", "bzImage", "config", "kernel.release"}));
    SAME(strip(read(to / "kernel.release")), manifest.word("release"));
    SAME(octal(mode_of(to / "bzImage")), octal(0644));

    const std::string good = read(to / "bzImage");
    write(toy.image, "broken");
    CHECK(toy.start("install", {"--install-dir=" + to.string()}).code != 0);
    SAME(read(to / "bzImage"), good);
}
