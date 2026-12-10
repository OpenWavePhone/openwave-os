#!/bin/sh
# Guest-side checks of the RPM-managed permissiond on a running system.
# Prints "RPMTEST PASS <name>" / "RPMTEST FAIL <name>" for the host to collect.
SERVICE=com.openwave.permissiond.service
BINARY=/System/Services/com.openwave.permissiond/bin/permissiond
STATE=/Data/System/Services/com.openwave.permissiond
LEGACY=/var/lib/openwave/permissions

result() { if [ "$1" = ok ]; then echo "RPMTEST PASS $2"; else echo "RPMTEST FAIL $2"; fi; }
check() {
    name=$1; shift
    output=$("$@" 2>&1); status=$?
    if [ $status -eq 0 ]; then result ok "$name"; else result bad "$name"; echo "RPMTEST detail $name: exit $status: $(echo "$output" | head -3 | tr '\n' ' ')"; fi
}

sleep 25
echo "RPMTEST begin boot=$(sed -n 's/.*openwave.rpmtest=\([^ ]*\).*/\1/p' /proc/cmdline)"

check "service is active" systemctl is-active --quiet $SERVICE
echo "RPMTEST detail is-enabled: $(systemctl is-enabled $SERVICE 2>&1)"
check "enabled by the package" sh -c "systemctl is-enabled $SERVICE | grep -qx enabled"
pid=$(systemctl show -p MainPID --value $SERVICE)
check "main process is the packaged executable" test "$(readlink /proc/$pid/exe)" = "$BINARY"
check "runs in the permissiond domain" grep -q ':openwave_permissiond_t:' /proc/$pid/attr/current
check "state directory is on the userdata image" sh -c "grep -q ' /Data ' /proc/self/mountinfo && test -d $STATE"
check "state directory is private" test "$(stat -c %a $STATE)" = 700
check "policy store is listed in the new location" sh -c "case \"\$(echo $STATE/*)\" in *policies.json*) true;; *) false;; esac"
check "legacy policy store is kept" sh -c "case \"\$(echo $LEGACY/*)\" in *policies.json*) true;; *) false;; esac"
check "identity record is written by the registrar" test -s /run/openwave/permissiond.pid.identity
check "system root is read-only" sh -c "! touch /System/Services/com.openwave.permissiond/rw-test"
check "service directory cannot be modified by an unprivileged user" \
    sh -c "! setpriv --reuid 1000 --regid 1000 --clear-groups touch /System/Services/com.openwave.permissiond/bin/x"
check "state directory cannot be read by an unprivileged user" \
    sh -c "! setpriv --reuid 1000 --regid 1000 --clear-groups ls $STATE"


systemctl restart $SERVICE; sleep 8
check "restart keeps the service active" systemctl is-active --quiet $SERVICE
check "state survives a restart" sh -c "case \"\$(echo $STATE/*)\" in *policies.json*) true;; *) false;; esac"
systemctl stop $SERVICE; sleep 3
check "stop deactivates the service" sh -c "! systemctl is-active --quiet $SERVICE"
check "identity record is invalidated on stop" sh -c "! test -s /run/openwave/permissiond.pid.identity"
systemctl start $SERVICE; sleep 8
check "start activates it again" systemctl is-active --quiet $SERVICE
echo "RPMTEST end"
systemctl poweroff --force
