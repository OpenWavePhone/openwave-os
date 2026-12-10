#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SOURCE_ROOTFS="${1:?Usage: scripts/make-systemd-image.sh SOURCE_ROOTFS WORK_DIR IMAGE}"
WORK="${2:?Specify a work directory under out/}"
IMAGE="${3:?Specify a new image path}"

source "$ROOT/env.sh" >/dev/null 2>&1 || true
SDK="${OPENWAVE_SDK:-$ROOT/toolchain}"
export PATH="$SDK/bin:$PATH:/usr/sbin:/sbin"

[[ -d "$SOURCE_ROOTFS" && ! -L "$SOURCE_ROOTFS" ]] || { echo "No rootfs directory: $SOURCE_ROOTFS" >&2; exit 1; }
case "$(realpath -- "$WORK")" in
    "$ROOT"/out/*) ;;
    *) echo "Work directory must be below $ROOT/out" >&2; exit 1 ;;
esac
[[ ! -e "$IMAGE" && ! -L "$IMAGE" ]] || { echo "Refusing to overwrite existing image: $IMAGE" >&2; exit 1; }

RUNTIME="$WORK/rootfs"
mkdir -p -- "$WORK" "$(dirname -- "$IMAGE")"
if [[ "$(realpath -- "$SOURCE_ROOTFS")" != "$(realpath -m -- "$RUNTIME")" ]]; then
    rm -rf -- "$RUNTIME"
    cp -a -- "$SOURCE_ROOTFS" "$RUNTIME"
fi
python3 "$ROOT/scripts/stage-systemd-rootfs.py" --rootfs "$RUNTIME" ${OPENWAVE_DAEMONS_STAGE:+--daemons-stage "$OPENWAVE_DAEMONS_STAGE"} --rpms "${OPENWAVE_RPM_DIR:-$ROOT/out/rpms/x86_64-unknown-openwave}"
if [[ -n "${OPENWAVE_SHELL_BINARY:-}" ]]; then
    # Test-only: run the launcher under test from the current build instead of the one in the source rootfs.
    install -m 0755 "$OPENWAVE_SHELL_BINARY" "$RUNTIME/System/Applications/com.openwave.shell/bin/ocean-launcher"
fi
if [[ "${OPENWAVE_TEST_RPM:-0}" == 1 ]]; then
    # Test-only: run the RPM lifecycle checks of the packaged permissiond inside the guest.
    install -D -m 0755 "$ROOT/userspace/qa/rpm-lifecycle.sh" "$RUNTIME/usr/libexec/openwave-test-rpm"
    mkdir -p -- "$RUNTIME/etc/systemd/system/multi-user.target.wants"
    cat > "$RUNTIME/etc/systemd/system/test-rpm.service" <<'UNIT'
[Unit]
Description=Test-only: RPM lifecycle checks
After=multi-user.target

[Service]
Type=oneshot
StandardOutput=journal+console
ExecStart=/usr/libexec/openwave-test-rpm
UNIT
    ln -sf ../test-rpm.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-rpm.service"
fi
if [[ "${OPENWAVE_TEST_CRASH:-0}" == 1 ]]; then
    mkdir -p -- "$RUNTIME/etc/systemd/system/multi-user.target.wants"
    printf '[Unit]\nDescription=Test-only crashing process\nAfter=systemd-coredump.socket multi-user.target\nWants=systemd-coredump.socket\n\n[Service]\nType=simple\nExecStart=/usr/bin/busybox timeout -s SEGV 1 /usr/bin/busybox sleep 30\n\n[Install]\nWantedBy=multi-user.target\n' > "$RUNTIME/etc/systemd/system/test-crash.service"
    ln -sf ../test-crash.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-crash.service"
fi
if [[ "${OPENWAVE_TEST_SERVICE:-0}" == 1 ]]; then
    # Test-only package that declares a system-wide service, registered the way the installer does.
    TESTBUILD="${OPENWAVE_APPDEPLOY_BUILD:?Set OPENWAVE_APPDEPLOY_BUILD to the appdeploy build directory}"
    BUNDLE="$RUNTIME/Applications/org.test.service"
    mkdir -p -m 0755 -- "$BUNDLE" "$BUNDLE/bin" "$RUNTIME/var/lib/appdeploy"
    chmod 0755 "$BUNDLE" "$BUNDLE/bin"
    install -m 0755 "$TESTBUILD/service-probe" "$BUNDLE/bin/app"
    install -m 0755 "$TESTBUILD/service-probe" "$BUNDLE/bin/svc"
    printf 'schema = 1\nid = "org.test.service"\nname = "Test service"\nversion = "1.0"\nexecutable = "bin/app"\n\n[[service]]\nname = "probe"\nexecutable = "bin/svc"\n' > "$BUNDLE/Application.toml"; chmod 0644 "$BUNDLE/Application.toml"
    SYSROOT_T="$SDK/sysroot/${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}"
    "$SYSROOT_T/lib64/ld-linux-x86-64.so.2" --library-path "$TESTBUILD:$SYSROOT_T/usr/lib:$SYSROOT_T/usr/lib64:$SYSROOT_T/lib64" \
        "$TESTBUILD/appdeploy-register" "$(realpath -- "$RUNTIME")" 1.0 org.test.service
fi
if [[ "${OPENWAVE_TEST_APPDEPLOY_QA:-0}" == 1 ]]; then
    # Test-only: stage the appdeploy acceptance hook, test packages and keys into the scratch root.
    OPENWAVE_ROOTFS="$RUNTIME" bash "$ROOT/userspace/appdeploy/tests/stage-qa.sh" stage
    if [[ -n "${OPENWAVE_APPDEPLOY_BUILD:-}" ]]; then
        # Run the package manager under test from the current sources, not from the staged rootfs.
        install -m 0755 "$OPENWAVE_APPDEPLOY_BUILD/libappdeploy.so.0.1.0" "$RUNTIME/usr/lib64/libappdeploy.so.0.1.0"
        install -m 0755 "$OPENWAVE_APPDEPLOY_BUILD/appdeploy-helper" "$RUNTIME/usr/libexec/openwave-appdeploy/appdeploy-helper"
    fi
fi
if [[ "${OPENWAVE_TEST_HOSTILE:-0}" == 1 ]]; then
    # Test-only package whose service tries things a package service must not be able to do.
    BUNDLE="$RUNTIME/Applications/org.test.hostile"
    mkdir -p -m 0755 -- "$BUNDLE" "$BUNDLE/bin"
    chmod 0755 "$BUNDLE" "$BUNDLE/bin"
    install -m 0755 "$TESTBUILD/service-probe" "$BUNDLE/bin/app"
    install -m 0755 "$TESTBUILD/service-hostile" "$BUNDLE/bin/svc"
    printf 'schema = 1\nid = "org.test.hostile"\nname = "Hostile test"\nversion = "1.0"\nexecutable = "bin/app"\n\n[[service]]\nname = "hostile"\nexecutable = "bin/svc"\n' > "$BUNDLE/Application.toml"; chmod 0644 "$BUNDLE/Application.toml"
    "$SYSROOT_T/lib64/ld-linux-x86-64.so.2" --library-path "$TESTBUILD:$SYSROOT_T/usr/lib:$SYSROOT_T/usr/lib64:$SYSROOT_T/lib64" \
        "$TESTBUILD/appdeploy-register" "$(realpath -- "$RUNTIME")" 1.0 org.test.hostile
fi
if [[ "${OPENWAVE_TEST_STOP:-0}" == 1 ]]; then
    # Test-only: stop and restart the test package service once the system is up.
    mkdir -p -- "$RUNTIME/etc/systemd/system/multi-user.target.wants"
    cat > "$RUNTIME/etc/systemd/system/test-stop-service.service" <<'UNIT'
[Unit]
Description=Test-only: stop and restart a package service
After=multi-user.target openwave-installed-services.service

[Service]
Type=oneshot
StandardOutput=journal+console
ExecStart=/bin/busybox sleep 8
ExecStart=/bin/busybox echo STOPTEST before: ACTIVE-CHECK
ExecStart=-/usr/bin/systemctl is-active org.test.service.probe.service
ExecStart=-/usr/bin/systemctl stop org.test.service.probe.service
ExecStart=-/usr/bin/systemctl is-active org.test.service.probe.service
ExecStart=-/usr/bin/systemctl start org.test.service.probe.service
ExecStart=/bin/busybox sleep 3
ExecStart=-/usr/bin/systemctl is-active org.test.service.probe.service
ExecStart=-/usr/bin/systemctl restart org.test.service.probe.service
ExecStart=/bin/busybox sleep 3
ExecStart=-/usr/bin/systemctl is-active org.test.service.probe.service
ExecStart=/bin/busybox echo STOPTEST done
UNIT
    ln -sf ../test-stop-service.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-stop-service.service"
fi
if [[ "${OPENWAVE_TEST_OCEAN_DIAG:-0}" == 1 ]]; then
    # Test-only: print what the Ocean session is doing, from inside the guest.
    mkdir -p -- "$RUNTIME/etc/systemd/system/multi-user.target.wants"
    cat > "$RUNTIME/etc/systemd/system/test-ocean-diag.service" <<'UNIT'
[Unit]
Description=Test-only: Ocean session diagnostics
After=multi-user.target

[Service]
Type=oneshot
StandardOutput=journal+console
ExecStart=/bin/busybox sleep 45
ExecStart=/bin/busybox echo OCEANDIAG begin
ExecStart=-/usr/bin/systemctl status openwave-ocean.service --no-pager -l
ExecStart=-/usr/bin/journalctl -u openwave-ocean.service -n 60 --no-pager -o cat
ExecStart=-/bin/busybox ls -l /dev/dri
ExecStart=-/usr/bin/journalctl --no-pager -o cat _SYSTEMD_USER_UNIT=wallpaperagentd.service -n 20
ExecStart=-/bin/busybox ls -ln /var/openwave /var/openwave/wallpaper
ExecStart=-/bin/busybox ls -ln /run/openwave
ExecStart=-/bin/busybox ls -ln /run/user/1000
ExecStart=-/usr/bin/journalctl --no-pager -o cat _SYSTEMD_USER_UNIT=com.openwave.promptd.service -n 20
ExecStart=-/bin/busybox tail -n 40 /run/user/1000/openwave-logs/ocean.stderr.log
ExecStart=-/bin/busybox sh -c 'for f in /run/openwave/*.identity; do echo "$f: $(cat $f)"; done; for p in $(pidof ocean-launcher openwave-portal); do echo "pid $p exe=$(readlink /proc/$p/exe) uid=$(stat -c %u /proc/$p) start=$(cut -d" " -f22 /proc/$p/stat)"; done'
ExecStart=-/usr/bin/systemctl --no-pager status user@1000.service
ExecStart=-/bin/busybox ps
ExecStart=/bin/busybox echo OCEANDIAG end
UNIT
    ln -sf ../test-ocean-diag.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-ocean-diag.service"
    cat > "$RUNTIME/usr/bin/test-ocean-probe" <<'PROBE'
#!/bin/busybox sh
B=/bin/busybox
read p rest < /run/openwave/ocean.pid.identity
echo "OCP=$p"
echo "exe=$($B readlink /proc/$p/exe)"
$B ls -ld /proc/$p
$B grep -E 'Uid|CapEff|NoNewPrivs' /proc/$p/status
$B id
PROBE
    chmod 0755 "$RUNTIME/usr/bin/test-ocean-probe"
    cat > "$RUNTIME/etc/systemd/system/test-ocean-probe.service" <<'UNIT'
[Unit]
Description=Test-only: probe ocean-launcher /proc as the ocean user
After=multi-user.target

[Service]
Type=oneshot
User=ocean
StandardOutput=journal+console
ExecStart=/bin/busybox sleep 45
ExecStart=/usr/bin/test-ocean-probe
UNIT
    ln -sf ../test-ocean-probe.service "$RUNTIME/etc/systemd/system/multi-user.target.wants/test-ocean-probe.service"
fi
if [[ "${OPENWAVE_TEST_PERMISSIVE:-0}" == 1 ]]; then
    mkdir -p -- "$RUNTIME/etc/systemd/system/openwave-selinux-enforcing.service.d"
    printf '[Service]\nExecStart=\nExecStart=/bin/busybox true\n' > "$RUNTIME/etc/systemd/system/openwave-selinux-enforcing.service.d/test-permissive.conf"
fi
if [[ "${OPENWAVE_BUILD_POLICY:-1}" == 1 ]]; then
    python3 "$ROOT/scripts/build-openwave-selinux.py" --sdk "$SDK" --target "${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}" \
        --stage "$RUNTIME" --output "$WORK/policy-build"
fi

source "$ROOT/scripts/steps/common.sh"
source "$ROOT/scripts/steps/image-functions.sh"
DATA_IMAGE="${OPENWAVE_DATA_IMAGE:-${IMAGE%.img}-data.img}"
make_split_images "$RUNTIME" "$IMAGE" "$DATA_IMAGE"
echo "Created systemd test images: $IMAGE and $DATA_IMAGE"
