#!/bin/bash
# test-steps.sh: tests the shell steps of the build (build/tools and cross/cross-files.sh) in an empty folder, with compilers
# that only pretend. The steps written in C++ have their tests in scripts/tool/tests.
source "$(dirname "$0")/../../scripts/tests/checks.sh"
steps=$root/build/tools phone=x86_64-unknown-openwave

# functions.sh
cat > options.sh <<END
source $steps/functions.sh
read_options "needed maybe? list+ yes!" "\$@"
echo "\${option[needed]}|\${option[maybe]}|\${option[list]//\$'\n'/,}|\${option[yes]}"
END
put "maybe?" # must not be taken for an option
check "options in both forms" same "$(bash options.sh --needed=a=b --list one --yes --list=two)" "a=b||one,two|yes"
check "a missing option" refuses "--needed is missing" bash options.sh --maybe=1
check "an unknown option" refuses "no option --other" bash options.sh --needed=1 --other=2
check "an option without its value" refuses "needs a value" bash options.sh --needed
mkdir names
touch names/{plain,'with space','number#1','cost$1','bad^name'}
find names -type f -print0 | LC_ALL=C sort -z | bash -c "source $steps/functions.sh; write_depfile d stamp"
check "names in a depfile" same "$(< d)" 'stamp: names/cost$$1 names/number\#1 names/plain names/with\ space'

# busybox.sh
put raw/bin/busybox program
mkdir -p raw/usr/bin
ln -s busybox raw/bin/sh
ln -s busybox raw/bin/cat
ln -s ../../bin/busybox raw/usr/bin/ls
program readelf 'echo "  Machine: Advanced Micro Devices X86-64"'
busybox() { "$steps/busybox.sh" --raw=raw --stage=busybox --readelf=./readelf --stamp=busybox.stamp "$@"; }
check "busybox" busybox --applet=cat --applet=ls
check "busybox has the chosen applets" same "$(ls busybox/bin | paste -sd' ') $(readlink busybox/bin/cat)" "busybox cat ls sh busybox"
check "busybox once more" unchanged busybox.stamp busybox --applet=cat --applet=ls
check "busybox without an applet" refuses grep busybox --applet=grep
check "busybox for another processor" refuses AArch64 busybox --applet=cat --machine=AArch64

# tzdata.sh
for name in africa antarctica asia australasia europe northamerica southamerica etcetera factory backward zone.tab zone1970.tab \
    zonenow.tab iso3166.tab LICENSE; do
    put "zones/$name" "$name"
done
put zones/version 2026e
program zic 'mkdir -p "$2/Europe" && echo data > "$2/Europe/Istanbul"'
tzdata() { "$steps/tzdata.sh" --source=zones --stage=tz --zic="$work/zic" --version=2026e --depfile=tz.d --stamp=tz.stamp "$@"; }
check "time zones" tzdata --timezone=Europe/Istanbul
check "the compiled zones and their tables" test -f tz/usr/share/zoneinfo/Europe/Istanbul -a -f tz/usr/share/zoneinfo/zone.tab
check "the phone's own zone" same "$(< tz/etc/timezone) $(readlink tz/etc/localtime)" "Europe/Istanbul ../usr/share/zoneinfo/Europe/Istanbul"
check "the depfile of the zones" holds tz.d "$work/zones/asia"
check "time zones once more" unchanged tz.stamp tzdata --timezone=Europe/Istanbul
check "an unknown zone" refuses Mars/Base tzdata --timezone=Mars/Base
put zones/version 2025a
check "other zones than expected" refuses 2026e tzdata --timezone=Europe/Istanbul

# host-tools.sh and meson-options.sh
check "programs of this computer" "$steps/host-tools.sh" --required sh --optional definitely-not-installed --stamp=host.stamp
check "one that is missing but not needed" holds host.stamp "optional definitely-not-installed missing"
check "one that is needed" refuses definitely-not-installed "$steps/host-tools.sh" --required definitely-not-installed --stamp=host.stamp
put meson/mod/meson.options "option('alpha', type : 'feature', value : 'auto')
option('beta', type : 'feature', value : 'enabled')
option('tools', type : 'feature', value : 'auto')
option('gamma', type : 'boolean', value : true)
"
check "Meson's features" same "$("$steps/meson-options.sh" --root=meson --module=mod --exclude=tools)" "-Dmod:alpha=disabled"
check "a module without options" refuses "is missing" "$steps/meson-options.sh" --root=meson --module=none

# llvm.sh
put llvm/file.txt $'one\n'
put llvm/llvm/CMakeLists.txt
git -C llvm init -q
git -C llvm add .
git -C llvm -c user.name=test -c user.email=test@example.invalid commit -qm x
put llvm.patch $'--- a/file.txt\n+++ b/file.txt\n@@ -1 +1 @@\n-one\n+two\n'
patch_llvm() { "$steps/llvm.sh" patch --source=llvm --patch="$work/llvm.patch" --stamp=llvm.stamp "$@"; }
check "LLVM's patch is only looked for" refuses "is not applied" patch_llvm --check-only
check "and the source stays the same" same "$(< llvm/file.txt)" one
check "LLVM's patch" says "patch applied" patch_llvm
check "is in the source" same "$(< llvm/file.txt)" two
check "LLVM's patch once more" says "already applied" patch_llvm
put llvm/file.txt $'other\n'
check "LLVM's patch on another source" refuses "nothing was changed" patch_llvm
check "which stays the same" same "$(< llvm/file.txt)" other
program tools/cmake 'echo "[$CFLAGS] $*" >> cmake.txt
case $1 in
-S) mkdir -p "$4" && : > "$4/CMakeCache.txt";;
--build) [ ! -f broken ] || { echo boom; exit 3; };;
--install) mkdir -p sdk/bin && : > sdk/bin/clang;;
esac'
build_llvm() { PATH=$work/tools:$PATH CFLAGS=-DLEAK "$steps/llvm.sh" build --source=llvm --build-dir=llvm-build --sdk=sdk "$@"; }
check "LLVM is only configured" build_llvm --configure-only
check "once, without env.sh's settings" same "$(cut -d ' ' -f 1-3 cmake.txt)" "[] -S llvm/llvm"
check "LLVM is built" build_llvm --jobs=3 --stamp=clang.stamp --depfile=clang.d
check "and installed" same "$(tail -n +2 cmake.txt)" $'[] --build llvm-build --parallel 3\n[] --install llvm-build'
check "the depfile of LLVM" holds clang.d llvm/llvm/CMakeLists.txt
check "without Git's files" lacks clang.d .git
touch broken
check "LLVM doesn't compile" refuses boom build_llvm --stamp=clang.stamp --depfile=clang.d

# cross-files.sh
cross=$root/cross/cross-files.sh
check "cross files for GN" "$cross" --sdk=/opt/sdk --target=$phone --sysroot=/opt/root --cmake-file=cross/o.cmake --meson-file=cross/o.ini \
    --stamp=cross/stamp --depfile=cross/d
for line in 'set(OPENWAVE_SDK "/opt/sdk")' 'set(CMAKE_SYSROOT "/opt/root")' '"x86_64"'; do check "$line" holds cross/o.cmake "$line"; done
for line in "'--sysroot=/opt/root'" "sys_root = '/opt/root'" "'/opt/sdk/bin/clang'"; do check "$line" holds cross/o.ini "$line"; done
sdk=$work/moved/sdk
check "cross files for an empty SDK" refuses "target headers missing" "$cross" --sdk "$sdk" --target aarch64-unknown-openwave
mkdir -p "$sdk/sysroot/aarch64-unknown-openwave/usr/include"
check "cross files for an SDK without a compiler" refuses "compiler tool missing" "$cross" --sdk "$sdk" --target aarch64-unknown-openwave
for name in clang clang++ llvm-ar ld.lld; do program "$sdk/bin/$name" :; done
check "cross files for an SDK" "$cross" --sdk "$sdk" --target aarch64-unknown-openwave
check "its Meson file" holds "$sdk/cmake/openwave-aarch64.ini" "'--target=aarch64-unknown-openwave', '--sysroot=$sdk/sysroot/aarch64-unknown-openwave'"
check "its CMake file finds the SDK by itself" lacks "$sdk/cmake/openwave-aarch64.cmake" "$sdk"
cp "$cross" "$sdk/cmake/cross-files.sh"
mv moved elsewhere
check "the SDK's own copy after it was moved" elsewhere/sdk/cmake/cross-files.sh --target aarch64-unknown-openwave
check "writes the new folder" holds elsewhere/sdk/cmake/openwave-aarch64.ini "$work/elsewhere/sdk/bin/clang"
check "another processor" refuses "unsupported architecture" "$cross" --target riscv64-unknown-openwave

# rootfs.sh, with an openwave-tool that only copies two files
program tree/scripts/openwave-tool '[ "$1 $2" = "assemble-rootfs --base" ] && mkdir -p "$OPENWAVE_ROOTFS/usr/lib64" "$OPENWAVE_ROOTFS/tmp" &&
cp "$3/file" "$OPENWAVE_ROOTFS/usr/lib64/file" && chmod 666 "$OPENWAVE_ROOTFS/usr/lib64/file" && chmod 775 "$OPENWAVE_ROOTFS/usr/lib64" &&
chmod 1777 "$OPENWAVE_ROOTFS/tmp" && ln -s usr "$OPENWAVE_ROOTFS/link" && echo "$OPENWAVE_TARGET_TRIPLE" > "$OPENWAVE_ROOTFS_REPORT"'
put tree/scripts/tool/main.cpp
put base/file base
mkdir stage
put mesa.json
rootfs() { "$steps/rootfs.sh" --root=tree --base=base --stage=stage --sysroot=sysroot --sdk=sdk --triple=$phone --mesa-record=mesa.json \
    --output=rootfs --report=report.json --input-glob="$work/zones/a*" --depfile=rootfs.d --stamp=rootfs.stamp; }
mkdir -p sysroot
check "the runtime tree" rootfs
check "only root may write to it, but everyone to /tmp" same "$(stat -c %a rootfs/usr/lib64 rootfs/usr/lib64/file rootfs/tmp | paste -sd' ')" "755 644 1777"
for name in base/file zones/africa tree/scripts/openwave-tool tree/scripts/tool/main.cpp; do check "its depfile has $name" holds rootfs.d "$work/$name"; done
stamp=$(< rootfs.stamp)
check "the runtime tree once more" unchanged rootfs.stamp rootfs
put base/file same
check "the runtime tree after a change of the same size" rootfs
check "has another stamp" test "$(< rootfs.stamp)" != "$stamp"

# image-tree.sh, with an openwave-tool that accepts everything
program tree/scripts/openwave-tool :
image() { "$steps/image-tree.sh" --root=tree --sdk=sdk --triple=$phone --rootfs=rootfs --work=image --boot-build=stage --rpms=stage --daemons-stage=stage \
    --systemd-stage=stage --dbus-stage=stage --sysroot=sysroot --depfile=image.d --stamp=image.stamp; }
check "a tree without the launcher" refuses "no launcher" image
put rootfs/System/Applications/com.openwave.shell/bin/ocean-launcher
check "the tree for the image" image
check "is a copy of the runtime tree" diff -r --no-dereference rootfs image
seen=" $(< image.stamp) "
check "the tree for the image once more" unchanged image.stamp image
for change in 'put rootfs/added' 'put rootfs/added text' 'ln -s added rootfs/new' 'chmod 755 rootfs/added' 'mv rootfs/added rootfs/renamed'; do
    $change
    check "the tree after: $change" image
    check "has another stamp" test "${seen/ "$(< image.stamp)" /}" = "$seen"
    seen+="$(< image.stamp) "
done

finish
