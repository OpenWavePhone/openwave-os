// The commands of openwave-tool. Each gets its words without the command's name and returns the exit code.
#pragma once

#include "base.h"

int apps_test_command(const Words &words);
int assemble_command(const Words &words);
int boot_command(const Words &words);
int boot_test_command(const Words &words);
int build_command(const Words &words);
int build_packages_command(const Words &words);
int build_rpm_command(const Words &words);
int compose_command(const Words &words);
int bundle_command(const Words &words);
int configure_command(const Words &words);
int export_command(const Words &words);
int external_command(const Words &words);
int fetch_command(const Words &words);
int files_command(const Words &words);
int headers_command(const Words &words);
int install_command(const Words &words);
int install_prebuilt_command(const Words &words);
int kernel_command(const Words &words);
int label_command(const Words &words);
int merge_command(const Words &words);
int mesa_command(const Words &words);
int os_sdk_command(const Words &words);
int owners_command(const Words &words);
int pack_command(const Words &words);
int patch_command(const Words &words);
int policy_stage_command(const Words &words);
int prebuilt_path_command(const Words &words);
int provides_command(const Words &words);
int selinux_command(const Words &words);
int sounds_command(const Words &words);
int sources_command(const Words &words);
int split_command(const Words &words);
int stage_command(const Words &words);
int validate_command(const Words &words);
int verify_compiler_command(const Words &words);
int verify_kernel_compiler_command(const Words &words);
int verify_sysroot_command(const Words &words);
