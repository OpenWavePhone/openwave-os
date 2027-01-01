// What the Android container's start program may do. userspace/security/selinux/tests checks the compiled policy.
#include "check.h"

TEST(the_container_start_program_only_passes_through_the_system)
{
    const std::string policy = read(root() / "userspace/security/selinux/openwave.cil"), may = "(allow openwave_lxc_t ";
    const auto times = [&](const std::string &rule) {
        size_t count = 0;
        for (size_t at = policy.find(rule); at != policy.npos; at = policy.find(rule, at + rule.size()))
            ++count;
        return rule + " " + std::to_string(count);
    };
    for (const std::string rule : {"openwave_default_t (dir (search)))", "openwave_runtime_t (dir (search getattr)))", "openwave_private_t (dir (search)))",
                                   "openwave_proc_t (dir (search)))", "openwave_sysfs_t (dir (search)))", "openwave_state_t (dir (search)))",
                                   "openwave_run_t (dir (search getattr)))", "openwave_security_t (filesystem (getattr)))",
                                   "openwave_waydroid_state_t\n       (dir (search read open getattr write add_name remove_name create)))"})
        SAME(times(may + rule), may + rule + " 1");
    for (const std::string type : {"default", "runtime", "private", "proc", "sysfs", "state", "run"})
        for (const std::string rule : {"(dir (read open write search)))", "(dir (read open search)))", "(dir (read open)))", "(file (read open)))", "(file (open read)))"}) {
            if (type == "proc" && has(rule, "(file (open read))"))
                continue; // it reads /proc/filesystems and its own status
            SAME(times(may + "openwave_" + type + "_t " + rule), may + "openwave_" + type + "_t " + rule + " 0");
        }
    for (const std::string rule : {"openwave_security_t (security (load_policy)))", "self (memfd_file", "self (process (execmem)))"})
        SAME(times(may + rule), may + rule + " 0");
    // Its settings are in memory files of their own type.
    for (const std::string rule : {"(typetransition openwave_lxc_t openwave_lxc_t memfd_file openwave_lxc_memfd_t)",
                                   "(neverallow openwave_lxc_t self (memfd_file (all)))",
                                   "(unix_stream_socket (create bind listen accept read write connect connectto))"})
        SAME(times(rule), rule + " 1");
}

TEST(the_waydroid_test_script_only_looks)
{
    const Path script = root() / "userspace/.qa/waydroid.start";
    const std::string text = read(script);
    for (const char *part : {"WAYDROID_QA overlay_path=%s status=missing-or-inaccessible", "WAYDROID_QA mountinfo START", "WAYDROID_QA LXC_LOG"})
        CHECK(has(text, part));
    for (const char *part : {"mkdir -p /var/lib/waydroid/overlay", "setenforce 0", "MNT_DETACH"})
        CHECK(!has(text, part));
    SAME(ask({.words = {"/bin/sh", "-n", script}}).errors, "");
}
