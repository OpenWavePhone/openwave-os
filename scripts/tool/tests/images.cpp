// Small real images: file owners, SELinux labels, and a disk that is used without being changed
#include "check.h"

#include "../digest.h"
#include "../json.h"
#include "../selinux.h"

#include <unistd.h>

namespace {

// The owner that debugfs shows for a file in an image
std::string owner_in(const Path &image, const std::string &file)
{
    const Words words = fields(ask({.words = {"debugfs", "-R", "stat " + file, image}}).output);
    std::string user, group;
    for (size_t i = 0; i + 1 < words.size(); ++i) {
        if (words[i] == "User:")
            user = words[i + 1];
        if (words[i] == "Group:")
            group = words[i + 1];
    }
    return user + ":" + group;
}

} // namespace

TEST(an_image_keeps_the_owners_of_service_files)
{
    needs({"fakeroot", "mke2fs", "debugfs"});
    const TemporaryFolder folder;
    const Path tree = folder.path / "root", image = folder.path / "owners.img";
    put(tree / "etc/passwd", "root:x:0:0::/:/bin/sh\nocean:x:1000:1000::/Data/Users/ocean:/bin/sh\n");
    make_folders(tree / "Data/Users/ocean");
    put(tree / "service-data", "a service's");
    put(tree / "system-file", "the system's");
    const Said said = ask({.words = {"fakeroot", "--", "bash", "-ec",
                                     "chown 42:43 \"$1/service-data\"\n\"$3\" image-owners \"$1\"\ntruncate -s 16M \"$2\"\nmke2fs -q -t ext4 -d \"$1\" \"$2\"",
                                     "_", tree, image, root() / "scripts/openwave-tool"},
                           .with = {{"OPENWAVE_IMAGE_BUILDER_UID", std::to_string(::getuid())}, {"OPENWAVE_IMAGE_BUILDER_GID", std::to_string(::getgid())}}});
    SAME(said.errors + std::to_string(said.code), "0");
    SAME(owner_in(image, "/system-file"), "0:0");
    SAME(owner_in(image, "/service-data"), "42:43");
    SAME(owner_in(image, "/Data/Users/ocean"), "1000:1000");
    SAME(information(tree / "service-data").st_uid, ::getuid());
}

TEST(labels_need_an_image_of_the_same_tree)
{
    needs({"mke2fs", "debugfs", "e2fsck"});
    const TemporaryFolder folder;
    const Path tree = folder.path / "root", image = folder.path / "raw.img";
    const Path policy = put(tree / policy_file(), "a policy");
    const Path contexts = put(tree / "etc/selinux/openwave/contexts/files/file_contexts", "/.* system_u:object_r:openwave_runtime_t:s0\n");
    put(tree / "init", "init");
    put(tree / "etc/init.d/appd", "service");
    put_link(tree / "etc/runlevels/default/appd", "/etc/init.d/appd");
    run({.words = {"truncate", "-s", "16M", image}});
    run({.words = {"mke2fs", "-q", "-t", "ext4", "-d", tree, image}});
    const auto label = [&](const std::string &output) {
        return tool({"label-ext4", "--rootfs", tree, "--image", image, "--output", folder.path / output});
    };
    Said said = label("labeled.img");
    SAME(said.code, 0);
    CHECK(has(said.output, "SUCCESS"));
    // Other files of rules would be ignored here, but not on the phone.
    for (const char *kind : {"local", "homedirs", "subs", "subs_dist", "bin"}) {
        const Path other = put(contexts.string() + "." + kind, "/init system_u:object_r:unexpected_t:s0\n");
        said = label("other.img");
        CHECK(said.code != 0 && has(said.errors, "companions"));
        CHECK(!present(folder.path / "other.img"));
        FAILS(prepare_policy_folders(tree), "companions");
        FAILS(verify_policy(tree, default_target), "companions");
        remove_file(other);
    }
    said = label("labeled.img");
    CHECK(said.code != 0 && has(said.errors, "overwrite"));
    write(policy, "a newer policy");
    said = label("stale.img");
    CHECK(said.code != 0 && has(said.errors, "disagree"));
    CHECK(!present(folder.path / "stale.img"));
}

TEST(a_guest_writes_only_into_the_second_image)
{
    needs({"qemu-img", "qemu-io"});
    const TemporaryFolder folder;
    const Path base = folder.path / "base.raw", over = folder.path / "over.qcow2";
    const auto disk = [](const std::string &format, const std::string &command, const Path &image) {
        const Said said = ask({.words = {"qemu-io", "-f", format, "-c", command, image}});
        return said.code == 0 && !has(said.output, "Pattern verification failed");
    };
    run({.words = {"qemu-img", "create", "-q", "-f", "raw", base, "1M"}});
    CHECK(disk("raw", "write -P 0x11 0 4096", base));
    const std::string before = sha256_of_file(base);
    run({.words = {"qemu-img", "create", "-q", "-f", "qcow2", "-F", "raw", "-b", base, over}});
    const Json chain = Json::parse(answer({.words = {"qemu-img", "info", "--output=json", "--backing-chain", over}}));
    SAME(chain.items.size(), size_t(2));
    SAME(chain.items[0].word("format"), "qcow2");
    SAME(chain.items[0].word("backing-filename-format"), "raw");
    SAME(real(chain.items[0].word("full-backing-filename")), real(base));
    SAME(chain.items[1].word("format"), "raw");
    CHECK(disk("qcow2", "write -P 0x22 0 4096", over));
    CHECK(disk("qcow2", "read -P 0x22 0 4096", over));
    CHECK(disk("raw", "read -P 0x11 0 4096", base));
    SAME(sha256_of_file(base), before);
    SAME(ask({.words = {"qemu-img", "check", over}}).code, 0);
}
