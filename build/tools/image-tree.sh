#!/bin/bash
# image-tree.sh: makes a copy of the runtime tree ready to start, and checks it
source "$(dirname "$0")/functions.sh"
read_options "root sdk triple rootfs work boot-build rpms daemons-stage systemd-stage dbus-stage sysroot host-rpm? input-root+
              depfile stamp" "$@"
for name in root sdk rootfs work boot-build rpms daemons-stage systemd-stage dbus-stage sysroot depfile; do
    option[$name]=$(realpath -m "${option[$name]}")
done
root=${option[root]} sdk=${option[sdk]} tree=${option[rootfs]} work=${option[work]}
[[ -f $tree/System/Applications/com.openwave.shell/bin/ocean-launcher ]] || fail "$tree has no launcher; build //:rootfs first"

show()
{
    echo "+ $*"
    "$@" < /dev/null
}

rm -rf -- "$work"
mkdir -p "$(dirname "$work")"
show cp -a -- "$tree" "$work"

export PATH=$sdk/bin:$PATH:/usr/sbin:/sbin OPENWAVE_SDK=$sdk OPENWAVE_TARGET_TRIPLE=${option[triple]} \
    OPENWAVE_BOOT_BUILD=${option[boot-build]} OPENWAVE_RPM_DIR=${option[rpms]} OPENWAVE_RUNTIME_STAGE=${option[daemons-stage]} \
    OPENWAVE_SYSTEMD_STAGE=${option[systemd-stage]} OPENWAVE_DBUS_STAGE=${option[dbus-stage]} \
    OPENWAVE_SYSTEMD_SYSROOT=${option[sysroot]}
[[ -z ${option[host-rpm]} ]] || export OPENWAVE_HOST_RPM=$(realpath "${option[host-rpm]}")
show "$root/scripts/openwave-tool" prepare-boot --rootfs "$work" --sdk "$sdk" --target "${option[triple]}"
show "$root/scripts/openwave-tool" validate-rootfs "$work"
show "$root/scripts/openwave-tool" selinux --verify-only --sdk "$sdk" --target "${option[triple]}" --stage "$work"

sum_of_tree "$work" | write_if_changed "${option[stamp]}"
mapfile -t folders < <(printf %s "${option[input-root]}")
find "${folders[@]}" "$tree" "${option[systemd-stage]}" "${option[dbus-stage]}" "${option[daemons-stage]}" "${option[rpms]}" \
    -type f -print0 | write_depfile "${option[depfile]}" "${option[stamp]}"
