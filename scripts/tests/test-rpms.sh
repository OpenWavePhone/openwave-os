#!/bin/bash
# Installs, upgrades, removes and reinstalls OpenWave's packages in an empty folder, with their scripts. The folder has a
# shell but no running systemd. Nothing is installed on this computer, and nothing is started.
#
#     scripts/tests/test-rpms.sh out/rpms/x86_64-unknown-openwave out/rpms-test/r2
set -eu
[ $# = 2 ] || { echo "Usage: $0 PACKAGES NEWER-PACKAGES (a folder with the same packages in a later release)"; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
rpms=${OPENWAVE_HOST_RPM:-$root/out/appdeploy-test/host-rpm}
if [ -d "$rpms" ]; then
    export PATH=$rpms/usr/bin:$PATH RPM_CONFIGDIR=$rpms/usr/lib/rpm
    export LD_LIBRARY_PATH=$rpms/usr/lib/$(uname -m)-linux-gnu:${LD_LIBRARY_PATH:-}
fi
names=(platform filesystem runtime appdeploy appd promptd permissiond)
services=System/Services permissiond=System/Services/com.openwave.permissiond
units=usr/lib/systemd/system unit=$units/com.openwave.permissiond.service
enabled=etc/systemd/system/multi-user.target.wants/com.openwave.permissiond.service

work=$(mktemp -d "$root/out/openwave-rpm-test-XXXXXX")
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT
tree=$work/root policies=$work/root/Data/$permissiond/policies.json kept='{"policies": ["kept"]}'
failures=0

check() { # DESCRIPTION COMMAND...
    if "${@:2}"; then echo "PASS $1"; else echo "FAIL $1"; failures=$((failures + 1)); fi
}
try_rpm() { unshare -Ur rpm --root "$tree" --dbpath /usr/lib/sysimage/rpm --nosignature "$@" 2>&1; }
rpm_() { local said; said=$(try_rpm "$@") || { echo "$said"; echo "rpm failed: $*"; exit 1; }; }
there() { local file; for file; do [ -e "$tree/$file" ] || [ -L "$tree/$file" ] || { echo "     /$file is missing"; return 1; }; done; }
absent() { local file; for file; do [ ! -e "$tree/$file" ] && [ ! -L "$tree/$file" ] || { echo "     /$file is there"; return 1; }; done; }
unchanged() { [ -z "$(try_rpm -V "$1")" ]; }
installed() { [ "$(try_rpm -qa --qf '%{NAME}-%{VERSION}-%{RELEASE}\n' | sort)" = "$(for file; do basename "$file" .rpm; done | sed 's/\.[^.]*$//' | sort)" ]; }
data_kept() { [ "$(cat "$policies")" = "$kept" ]; }
refuses_to_remove() { ! try_rpm -e "$1" > /dev/null && there "$2"; }
packages_in() { # leaves their files in $files
    local name file
    files=()
    for name in "${names[@]}"; do
        file=$(find "$1" -maxdepth 1 -name "openwave-$name-[0-9]*.rpm" | sort | head -1)
        [ -n "$file" ] || { echo "$1 has no package openwave-$name"; exit 1; }
        files+=("$(realpath "$file")")
    done
}
packages_in "$1"
first=("${files[@]}")
packages_in "$2"
second=("${files[@]}")

# This computer's shell with its libraries, for the packages' scripts
for file in /usr/bin/dash $(ldd /usr/bin/dash | grep -o '/[^ ]*'); do
    install -D "$file" "$tree$file"
done
mkdir -p "$tree/bin"
ln -s ../usr/bin/dash "$tree/bin/sh"

echo "== installation"
rpm_ -i "${first[@]}"
check "every package is in the database" installed "${first[@]}"
check "permissiond is in its own folder" [ -x "$tree/$permissiond/bin/permissiond" ]
check "its mode is 755" [ "$(stat -c %a "$tree/$permissiond/bin/permissiond")" = 755 ]
check "no service is at its former place" absent $services/{permissiond,appd,openwave-namespace-keeper,promptd}
check "the unit isn't enabled by a link of the package" absent $units/multi-user.target.wants/com.openwave.permissiond.service
check "unit, preset and folder rule of permissiond" there $unit usr/lib/systemd/system-preset/50-com.openwave.permissiond.preset \
    usr/lib/tmpfiles.d/com.openwave.permissiond.conf
check "appd with its programs, unit and preset" there $services/com.openwave.appd/bin/{appd,openwave-namespace-keeper} $services/openwave-launch \
    $units/com.openwave.appd.service usr/lib/systemd/system-preset/50-com.openwave.appd.preset
check "promptd with a unit and preset for users" there $services/com.openwave.promptd/bin/promptd \
    usr/lib/systemd/user/com.openwave.promptd.service usr/lib/systemd/user-preset/50-com.openwave.promptd.preset
check "its unit isn't enabled by a link either" absent usr/lib/systemd/user/default.target.wants
check "appdeploy with its libraries, keys and settings" there $services/com.openwave.appdeploy/bin/appdeploy-helper usr/bin/appdeploy \
    usr/lib64/libappdeploy.so.0 usr/lib64/librpm.so.10 usr/lib/rpm/macros etc/appdeploy/keys/application/openwave-developer.asc \
    etc/rpm/macros.appdeploy usr/lib/tmpfiles.d/com.openwave.appdeploy.conf
check "appdeploy brings nothing that the system has or doesn't need" absent usr/libexec/openwave-appdeploy usr/include \
    usr/lib64/libselinux.so.1 usr/lib64/libcrypto.so.3
check "the database is part of the system" there usr/lib/sysimage/rpm/rpmdb.sqlite
check "no data is part of the system" absent var/lib/rpm var/lib/openwave var/lib/appdeploy var/cache/appdeploy Data/System
check "permissiond owns no data" eval '! try_rpm -ql openwave-permissiond | grep -E "^/(Data|var)"'
for name in appdeploy appd promptd permissiond; do
    check "openwave-$name is as it was packed" unchanged openwave-$name
done
check "the scripts started and enabled nothing" absent run etc/systemd
systemctl --root="$tree" preset com.openwave.permissiond.service 2> /dev/null
check "the preset enables permissiond" [ "$(systemctl --root="$tree" is-enabled com.openwave.permissiond.service)" = enabled ]
check "with a link in /etc" [ -L "$tree/$enabled" ]
systemctl --root="$tree" --global preset com.openwave.promptd.service 2> /dev/null
check "the preset enables promptd for every user" there etc/systemd/user/default.target.wants/com.openwave.promptd.service

mkdir -p "${policies%/*}"
echo "$kept" > "$policies"

echo "== upgrade"
rpm_ -U "${second[@]}"
check "the later release replaced the first" installed "${second[@]}"
check "permissiond is there and enabled" there $permissiond/bin/permissiond $unit $enabled
check "it is as it was packed" unchanged openwave-permissiond
check "its data is unchanged" data_kept

echo "== removal"
rpm_ -e openwave-permissiond
check "permissiond is gone" absent $permissiond $unit usr/lib/systemd/system-preset/50-com.openwave.permissiond.preset \
    usr/lib/tmpfiles.d/com.openwave.permissiond.conf
check "the other services are there" there $services/openwave-identityd
check "its data is unchanged" data_kept

echo "== installation again"
rpm_ -i "${second[6]}"
check "permissiond is back" there $permissiond/bin/permissiond $unit
check "its data is unchanged" data_kept
rpm_ -i --replacepkgs "${second[6]}"
check "it is in the database once" installed "${second[@]}"

echo "== dependencies"
check "openwave-filesystem can't be removed" refuses_to_remove openwave-filesystem $services
check "openwave-runtime can't be removed" refuses_to_remove openwave-runtime $services/openwave-identityd
check "openwave-appd can't be removed" refuses_to_remove openwave-appd $services/com.openwave.appd/bin/appd
check "openwave-appdeploy can't be removed" refuses_to_remove openwave-appdeploy $services/com.openwave.appdeploy/bin/appdeploy-helper
mkdir "$work/empty"
alone() { local tree=$work/empty; ! try_rpm -i "${second[6]}" > /dev/null && absent $permissiond; }
check "permissiond can't be installed alone" alone

echo "== owners"
twice=$(for name in "${names[@]}"; do try_rpm -ql --dump "openwave-$name" | awk '$5 !~ /^0*4/ {print $1}' | sort -u; done | sort | uniq -d)
check "no file belongs to two packages${twice:+: $twice}" [ -z "$twice" ]
unowned=$(find "$tree/System" -type f -printf '/System/%P\n' | while read -r file; do try_rpm -qf "$file" > /dev/null || echo "$file"; done)
check "every file in /System belongs to a package${unowned:+: $unowned}" [ -z "$unowned" ]

echo "== a new image from an older system"
older=$work/older setting=etc/openwave/appd.conf
mkdir -p "$older/etc/openwave"
echo "[Services]" > "$older/$setting"
"$root/scripts/openwave-tool" install-rpms --root "$older" --rpms "$1" "${names[@]/#/openwave-}" > "$work/said" 2>&1 || cat "$work/said"
check "appd's own settings are used" cmp -s "$older/$setting" "$root/config/appd/appd.conf"
check "and none are left beside them" [ ! -e "$older/$setting.rpmnew" ]

echo "$failures failed"
[ "$failures" = 0 ]
