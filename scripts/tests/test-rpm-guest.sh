#!/bin/bash
# Starts a phone with the services from our packages and the data of an earlier release, and then the system of a later
# release with the same data. SELinux is enforcing, and userspace/.qa/rpm-lifecycle.sh does the checks inside. Everything
# happens in images in out/. Only for x86_64, like scripts/openwave-tool test-boot.
#
#     scripts/tests/test-rpm-guest.sh out/rpms/x86_64-unknown-openwave out/rpms-test/r2
set -eu
[ $# = 2 ] || { echo "Usage: $0 PACKAGES NEWER-PACKAGES (a folder with the same packages in a later release)"; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
first=$(realpath "$1") second=$(realpath "$2")
rpms=${OPENWAVE_HOST_RPM:-$root/out/appdeploy-test/host-rpm}
tests=$root/out/systemd-test data=$root/out/systemd-test/rpm-data.img
store='{"schemaVersion":1,"policies":[{"id":"org.test.seed","permission":"files.read","decision":"allow"}]}'
service=/System/Services/com.openwave.permissiond former=/SystemData/var/lib/openwave/permissions/policies.json
failures=0
export PATH=$PATH:/usr/sbin:/sbin

check() { # DESCRIPTION COMMAND...
    if "${@:2}"; then echo "PASS $1"; else echo "FAIL $1"; failures=$((failures + 1)); fi
}
into() { debugfs -w -R "$2" "$1" > /dev/null 2>&1 || { echo "debugfs failed: $2"; exit 1; }; }
text_of() { debugfs -R "cat $2" "$1" 2> /dev/null; }
label_of() { debugfs -R "ea_get $2 security.selinux" "$1" 2>&1 | sed -n 's/.*system_u:object_r:\([a-z_]*\):s0.*/\1/p' | head -1; }
# A phone that was switched off in the middle of its work leaves changes in the journal.
settle() { e2fsck -fp "$1" > /dev/null 2>&1 || true; }

make_image() { # NAME PACKAGES
    echo "== making $1 with $2"
    rm -rf "$tests/$1.img" "$tests/$1-data.img" "$tests/work-$1"
    mkdir -p "$root/out/logs"
    OPENWAVE_TEST_RPM=1 OPENWAVE_RPM_DIR=$2 OPENWAVE_DAEMONS_STAGE=${OPENWAVE_DAEMONS_STAGE:-$tests/daemons-stage4} \
        bash "$root/scripts/make-systemd-image.sh" "$root/rootfs" "$tests/work-$1" "$tests/$1.img" > "$root/out/logs/$1.log" 2>&1 ||
        { tail -20 "$root/out/logs/$1.log"; exit 1; }
}

# The permissions that an earlier release kept in /var
add_former_store() {
    local base=/SystemData/var/lib/openwave seed
    seed=$(mktemp)
    echo "$store" > "$seed"
    into "$data" "mkdir $base"
    into "$data" "mkdir $base/permissions"
    into "$data" "write $seed $former"
    rm "$seed"
    into "$data" "sif $base mode 040700"
    into "$data" "sif $base/permissions mode 040700"
    into "$data" "sif $former mode 0100600"
    into "$data" "ea_set $base security.selinux \"system_u:object_r:openwave_state_t:s0\""
    into "$data" "ea_set $base/permissions security.selinux \"system_u:object_r:openwave_permission_state_t:s0\""
    into "$data" "ea_set $former security.selinux \"system_u:object_r:openwave_permission_state_t:s0\""
}

# Denials that the test's own commands cause, and two that are known: the launcher's signal, and the private temporary
# folders that are left from the first start because QEMU just ends.
expected='comm="(journalctl|openwave-test-r|sha256sum)"|function="method_poweroff"|comm="ocean-launcher".*tclass=process|comm="systemd-tmpfile".*systemd-private-'

start_phone() { # NUMBER SYSTEM-IMAGE
    local said=$tests/boot-rpm-$1.log line denials
    rm -rf "$tests/boot-rpm-$1"
    "$root/scripts/openwave-tool" test-boot --image "$2" --data-image "$data" --output "$tests/boot-rpm-$1" --selinux enforcing \
        --keep-changes --memory 2048 --smp 2 --seconds 150 --extra "openwave.rpmtest=$1" --audit-unlimited
    sed 's/\x1b\[[0-9;?:]*[A-Za-z]//g' "$tests/boot-rpm-$1/serial.log" | tr '\r' '\n' > "$said"
    grep -v 'audit:' "$said" | sed -n 's/.*RPMTEST //p' > "$said.results" || true
    check "start $1: the checks ran" grep -qE '^(PASS|FAIL) ' "$said.results"
    while read -r line; do
        case $line in
        "PASS "*) check "start $1: ${line#PASS }" true ;;
        "FAIL "*) check "start $1: ${line#FAIL }" false ;;
        "detail "*) echo "     $line" ;;
        esac
    done < "$said.results"
    settle "$data"
    check "start $1: the permissions are in the service's folder" [ "$(text_of "$data" $service/policies.json)" = "$store" ]
    check "start $1: the former file is unchanged" [ "$(text_of "$data" $former)" = "$store" ]
    check "start $1: the folder has its label" [ "$(label_of "$data" $service)" = openwave_permission_state_t ]
    check "start $1: the file has its label" [ "$(label_of "$data" $service/policies.json)" = openwave_permission_state_t ]
    if [ "$1" = 1 ]; then
        check "start 1: the former permissions were taken over" grep -q 'migrated the earlier policy store' "$said"
    else
        check "start $1: nothing was taken over again" eval '! grep -q "migrated the earlier policy store" "$said"'
    fi
    settle "$2"
    check "start $1: the program has its label" [ "$(label_of "$2" $service/bin/permissiond)" = openwave_permissiond_exec_t ]
    denials=$(grep 'avc:  denied' "$said" | grep -vE "$expected" | sed 's/.*avc:  denied//' | cut -c1-200 || true)
    check "start $1: no unexpected SELinux denials${denials:+: $denials}" [ -z "$denials" ]
}

release_in() { # the release of permissiond in the package database of an image
    local folder=$tests/rpm-database
    rm -rf "$folder"
    mkdir -p "$folder/usr/lib/sysimage/rpm"
    debugfs -R "dump /usr/lib/sysimage/rpm/rpmdb.sqlite $folder/usr/lib/sysimage/rpm/rpmdb.sqlite" "$1" > /dev/null 2>&1
    (
        if [ -d "$rpms" ]; then
            export PATH=$rpms/usr/bin:$PATH RPM_CONFIGDIR=$rpms/usr/lib/rpm
            export LD_LIBRARY_PATH=$rpms/usr/lib/$(uname -m)-linux-gnu:${LD_LIBRARY_PATH:-}
        fi
        rpm --root "$folder" --dbpath /usr/lib/sysimage/rpm -q --qf '%{VERSION}-%{RELEASE}' openwave-permissiond
    )
    rm -rf "$folder"
}

make_image rpm-a "$first"
make_image rpm-b "$second"
cp --sparse=always "$tests/rpm-a-data.img" "$data"
add_former_store
echo "== first start: the first release"
start_phone 1 "$tests/rpm-a.img"
echo "== second start: the later release with the same data"
start_phone 2 "$tests/rpm-b.img"
echo "== package databases"
release=$(release_in "$tests/rpm-a.img")
check "the first image has release 1 (it has $release)" [ "$release" = 1.0.0-1 ]
release=$(release_in "$tests/rpm-b.img")
check "the second image has release 2 (it has $release)" [ "$release" = 1.0.0-2 ]

echo "$failures failed"
[ "$failures" = 0 ]
