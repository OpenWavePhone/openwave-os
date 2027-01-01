// What prepare-boot does with a tree: its folders and accounts, links as the phone sees them, services and old policies
#include "check.h"

#include "../parts.h"
#include "../runtime.h"
#include "../selinux.h"
#include "../systemd.h"

namespace {

const std::string database = "root:x:0:0::/:/bin/sh\nocean:x:1000:1000::/Data/Users/ocean:/bin/sh\n";
const std::string moved = "var/lib/openwave-accounts/passwd", to_moved = "../var/lib/openwave-accounts/passwd";

} // namespace

TEST(only_the_configured_policy_version_survives)
{
    const TemporaryFolder folder;
    for (const std::string &name : {std::string("policy.30"), std::string("policy.35"), policy_name(), std::string("other.txt")})
        put(folder.path / name, "x");
    remove_old_policies(folder.path);
    SAME(sorted(names_in(folder.path)), (Words{"other.txt", policy_name()}));
}

TEST(accounts_move_to_var_once)
{
    const TemporaryFolder folder;
    const Path passwd = put(folder.path / "etc/passwd", database), file = folder.path / moved;
    prepare_layout(folder.path);
    SAME(link_target(passwd), to_moved);
    SAME(read(passwd), database);
    SAME(octal(mode_of(file)), "644");
    const ino_t before = information(file).st_ino;
    prepare_layout(folder.path);
    SAME(information(file).st_ino, before);
    SAME(read(file), database);
}

TEST(accounts_that_look_wrong_are_left_alone)
{
    for (const std::string problem : {"foreign link", "broken link", "linked copy", "other copy", "open folder"}) {
        const TemporaryFolder folder;
        const Path &tree = folder.path;
        const Path passwd = put(tree / "etc/passwd", "root:x:0:0::/:/bin/sh\n"), file = tree / moved, other = put(tree / "keep", "untouched");
        make_folders(file.parent_path());
        set_mode(file.parent_path(), 0755);
        if (problem == "foreign link" || problem == "broken link") {
            remove_file(passwd);
            put_link(passwd, problem == "foreign link" ? other.string() : to_moved);
        } else if (problem == "linked copy") {
            put_link(file, other);
        } else if (problem == "other copy") {
            put(file, "different:x:42:43::/:/bin/false\n");
        } else {
            set_mode(file.parent_path(), 0777);
        }
        const auto now = [&] { return is_link(passwd) ? link_target(passwd) : read(passwd); };
        const std::string before = now();
        FAILS(prepare_layout(tree), "");
        SAME(now(), before);
        SAME(read(other), "untouched");
        CHECK(!present(tree / "var/log"));
    }
}

TEST(a_linked_folder_never_leads_out_of_the_tree)
{
    const TemporaryFolder folder;
    const Path tree = folder.path / "root", outside = folder.path / "outside";
    put(outside / "keep", "untouched");
    make_folders(tree);
    put_link(tree / "etc", outside);
    FAILS(prepare_layout(tree), "directory symlink");
    SAME(names_in(outside), (Words{"keep"}));
    CHECK(!present(tree / "var"));
}

TEST(the_tree_itself_is_not_a_link)
{
    const TemporaryFolder folder;
    const Path outside = folder.path / "outside", tree = folder.path / "root";
    make_folders(outside);
    put_link(tree, outside);
    const Said said = tool({"prepare-boot", "--help"});
    SAME(said.code, 0);
    FAILS(prepare_layout(tree), "");
    SAME(names_in(outside), Words{});
}

TEST(links_are_followed_inside_the_tree)
{
    const TemporaryFolder folder;
    put(folder.path / "target", "on the phone");
    put_link(folder.path / "link", "/target");
    SAME(read(guest_path(folder.path, "/link")), "on the phone");
    put_link(folder.path / "circle", "/circle");
    FAILS(guest_path(folder.path, "/circle"), "loop");
}

TEST(the_diagnostic_shell_gets_its_own_root)
{
    const TemporaryFolder folder;
    const Path services = folder.path / "services", tree = folder.path / "root", shell = "usr/share/openwave/diagshell";
    make_folders(tree);
    make_folders(services / "System/Services");
    make_folders(services / shell / "proc");
    put(services / "usr/lib/systemd/system/diagshell@.service", read(root() / "userspace/daemons/logger/diagshell@.service"));
    const Path program = put(services / shell / "bin/diagshell", "program", 0755);
    put_link(services / shell / "bin/sh", "busybox");
    const auto problems = [&] {
        stage_services(services, tree);
        Words about = problems_of(tree);
        std::erase_if(about, [](const std::string &problem) { return !has(problem, "diagshell"); });
        return about;
    };
    SAME(problems(), Words{});
    CHECK(is_folder(tree / shell / "proc"));
    CHECK(is_link(tree / shell / "bin/sh"));
    remove_file(program);
    remove_file(tree / shell / "bin/diagshell");
    SAME(problems(), (Words{"diagshell@.service: missing executable /bin/diagshell"}));
}
