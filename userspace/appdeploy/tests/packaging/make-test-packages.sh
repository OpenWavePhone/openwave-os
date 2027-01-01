#!/bin/bash
# make-test-packages.sh: makes the packages that appdeploy's tests install, and the keys they are signed with
program=make-test-packages.sh
here=$(dirname -- "$(readlink -f -- "${BASH_SOURCE[0]}")")
root=$(cd -- "$here/../../../.." && pwd)
source "$root/userspace/packer/packer.sh"

usage()
{
    cat <<'END'
Usage: make-test-packages.sh --out=FOLDER [--host-rpm=FOLDER]

Makes the folders packages/signed, packages/unsigned and keys, and the file fingerprints.txt with the fingerprints of the keys.
The RPM programs are those that fetch-host-rpm-tools.sh has put into FOLDER (default: host-rpm in the --out folder). If there
are none, the ones of this computer are used. OPENWAVE_SDK can name another SDK than toolchain/.
END
}

# run COMMAND...: shows what the command prints only if it fails
run()
{
    said=$("$@" 2>&1) || fail "$1 failed:"$'\n'"$said"
}

# make_key TAG FOLDER NAME: the key's fingerprint is in key[TAG], and its public half in FOLDER
declare -A key=() public_key=()
make_key()
{
    local person="AppDeploy Test $3 Key <$1@appdeploy.test>"
    if [[ ! -s $GNUPGHOME/$1.fpr ]]; then
        run gpg --batch --pinentry-mode loopback --passphrase '' --quick-generate-key "$person" rsa3072 sign never
        gpg --batch --with-colons --fingerprint "=$person" | sed -n '/^fpr:/{s/[^0-9A-F]//g;p;q}' > "$GNUPGHOME/$1.fpr"
    fi
    key[$1]=$(< "$GNUPGHOME/$1.fpr")
    public_key[$1]=$out/keys/$2/$1.asc
    mkdir -p "$out/keys/$2"
    gpg --batch --armor --export "${key[$1]}" > "${public_key[$1]}"
}

# declaration ID VERSION [KIND [PERMISSION]]: an Application.toml
declaration()
{
    local kind=${3:-application} name=${1##*.}
    cat <<END
schema = 1
id = "$1"
name = "${name^}"
version = "$2"
kind = "$kind"
$([[ $kind != application ]] || echo 'executable = "bin/hello"')
runtime = "openwave-qt"
single_instance = true
accepts_paths = false

[sandbox]
profile = "standard"

[permissions]
request = [${4:+\"$4\"}]
END
}

# package NAME VERSION [FILE...] [WORD...]
# A FILE is PATH=TEXT, or PATH->TARGET for a link, or PATH+MODE for a copy of the program hello. A path without / in front is
# in the application's folder. The words are:
#   system         a package of the system, and not an application
#   library        an application without a program
#   no-class       a package that doesn't say which of the two it is
#   key:TAG        whose key signs it (default: app); key: for no signature
#   publisher:TAG  whose public key is in it
#   needs:NAME     what it requires
#   may:NAME       a permission it asks for
#   toml:TEXT      another Application.toml than the usual one
#   spec:TEXT      more for the spec file, such as scripts
package()
{
    local name=$1 version=$2 class=application kind=application signer=app publisher= needs= may= toml= more= class_line word path
    local top=$out/build/$1-$2 file=$1-$2-1.$processor.rpm
    local stage=$top/stage base=$top/stage/Applications/$1
    rm -rf "$top"
    mkdir -p "$top"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS,stage}
    for word in "${@:3}"; do
        case $word in
        system) class=system-package ;;
        library) kind=library ;;
        no-class) class= ;;
        key:*) signer=${word#*:} ;;
        publisher:*) publisher=${word#*:} ;;
        needs:*) needs=${word#*:} ;;
        may:*) may=${word#*:} ;;
        toml:*) toml=${word#*:} ;;
        spec:*) more=${word#*:} ;;
        *)
            path=${word%%[=+]*} path=${path%%->*}
            word=${word#"$path"}
            [[ $path == /* ]] && path=$stage$path || path=$base/$path
            mkdir -p "${path%/*}"
            case $word in
            =*) printf '%s\n' "${word#=}" > "$path" ;;
            '->'*) ln -s "${word#->}" "$path" ;;
            +*) install -m "${word#+}" "$hello" "$path" ;;
            *) fail "$name: what is $word?" ;;
            esac
            ;;
        esac
    done
    if [[ $class != system-package ]]; then
        mkdir -p "$base"
        printf '%s\n' "${toml:-$(declaration "$name" "$version" "$kind" "$may")}" > "$base/Application.toml"
        [[ $kind != application || -e $base/bin/hello ]] || install -Dm 755 "$hello" "$base/bin/hello"
        [[ -z $publisher ]] || install -Dm 644 "${public_key[$publisher]}" "$base/share/openwave/publisher.asc"
    fi
    class_line=${class:+"Provides: openwave-$class($name) = $version"}
    cat > "$top/SPECS/$name.spec" <<END
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
AutoReqProv: no
Name: $name
Version: $version
Release: 1
Summary: $name (appdeploy test package)
License: MIT
BuildArch: $processor
$class_line
${needs:+Requires: $needs}

%description
Test package for OpenWave appdeploy.
$more

%install
cp -a '$stage/.' %{buildroot}/

%files
$(find "$stage" -mindepth 2 -type d -printf '%%dir %%attr(0755,root,root) "/%P"\n' -o -type f -printf '%%attr(%m,root,root) "/%P"\n' -o -type l -printf '%%attr(-,root,root) "/%P"\n')
END
    run rpmbuild "${rpm_settings[@]}" -bb --target "$processor" --define "_topdir $top" --define '_rpmformat 4' \
        --define '_binary_payload w9.gzdio' --define '_buildhost appdeploy-test' --define '_binary_filedigest_algorithm 8' \
        --define 'source_date_epoch_from_changelog 0' --define 'use_source_date_epoch_as_buildtime 1' \
        --define 'clamp_mtime_to_source_date_epoch 1' "$top/SPECS/$name.spec"
    cp "$top"/RPMS/*/"$file" "$packages/unsigned/"
    cp "$packages/unsigned/$file" "$packages/signed/"
    [[ -z $signer ]] || run rpmsign --addsign --define "_gpg_name ${key[$signer]}" --define "_gpg_path $GNUPGHOME" "$packages/signed/$file"
    echo "built $file signed-by=${signer:-nobody}"
}

read_options "out host-rpm" "$@"
[[ -n ${option[out]:-} ]] || wrong_usage "where to? --out is missing"
umask 022
mkdir -p "${option[out]}"
out=$(readlink -f -- "${option[out]}")
sdk=${OPENWAVE_SDK:-$root/toolchain}
triple=${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}
processor=${triple%%-*}
host=${option[host-rpm]:-$out/host-rpm}
if [[ -x $host/usr/bin/rpmbuild ]]; then
    host=$(readlink -f -- "$host") libraries=("$host"/usr/lib/*-linux-gnu)
    export PATH=$host/usr/bin:$PATH RPM_CONFIGDIR=$host/usr/lib/rpm
    export LD_LIBRARY_PATH=${libraries[0]}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
elif [[ -n ${option[host-rpm]:-} ]] || ! command -v rpmbuild rpmsign > /dev/null; then
    fail "no RPM programs in $host; run fetch-host-rpm-tools.sh first"
fi
packages=$out/packages hello=$out/build/hello
export GNUPGHOME=$out/gnupg HOME=$out/home SOURCE_DATE_EPOCH=1700000000
rm -rf "$packages"
mkdir -p "$packages"/{signed,unsigned} "$out"/{build,home}
mkdir -pm 700 "$GNUPGHOME"

# RPM makes packages for another processor than this computer's only if its settings say so
rpm_settings=()
if [[ $processor != "$(uname -m)" ]]; then
    echo "buildarch_compat: $(uname -m): $processor" > "$out/build/rpmrc"
    rpm_settings=(--rcfile "${RPM_CONFIGDIR:-/usr/lib/rpm}/rpmrc:$out/build/rpmrc")
fi

make_key app application Application
make_key system system System
make_key untrusted untrusted Untrusted
make_key rival rival Rival
run "$sdk/bin/clang" --target="$triple" --sysroot="$sdk/sysroot/$triple" -O2 -fPIC \
    '-Wl,-rpath,$ORIGIN/../lib:/usr/lib64:/usr/lib' "$here/hello.c" -o "$hello"

test=org.openwave.test android=org.openwave.androidsupport

package $test.hello 1.0.0
package $test.hello 2.0.0 may:files.read
package $test.lib 1.0.0 library 'lib/libappdeploytest.so.1=library payload'
package $test.viewer 1.0.0 "needs:$test.lib >= 1.0"
package $test.cleanup 1.0.0 library share/data/deep/er/file.txt=x resources/a.txt=a

package openwave-test-sys-a 1.0.0 system key:system "/opt/openwave-test/shared.txt=from a"
package openwave-test-sys-b 1.0.0 system key:system "/opt/openwave-test/shared.txt=from b"
package openwave-test-sys-link 1.0.0 system key:system /opt/openwave-test-link/lib/libdemo.so.1.0=library \
    "/opt/openwave-test-link/lib/libdemo.so.1->libdemo.so.1.0"
package $android 1.0.0 system key:system bin/tool=tool lib64/libdemo.so.1.0=library "lib64/libdemo.so.1->libdemo.so.1.0"
package $android 0.9.0 system key:system bin/tool=tool /opt/openwave-test/escape.txt=outside
package $android 0.1.0
package openwave-test-sys-intruder 1.0.0 system key:system /Applications/$android/bin/tool=intruder
package openwave-test-sys-unowned 1.0.0 system key:system /opt/openwave-test/unowned.txt=overwrites
package openwave-test-sys-bad 1.0.0 system /opt/openwave-test/signed-by-application-key.txt=x
package openwave-test-sys-etc 1.0.0 system key:system /etc/selinux/config=SELINUX=disabled

package $test.badtoml 1.0.0 toml:"$(declaration $test.badtoml 1.0.0 | sed 's,bin/hello,../../etc/passwd,')"
package $test.mismatch 1.0.0 toml:"$(declaration $test.other 1.0.0)"
package $test.reserved 1.0.0 toml:"$(declaration com.openwave.test.reserved 1.0.0)"
package $test.opener 1.0.0 toml:"$(declaration $test.opener 1.0.0 | sed 's/^accepts_paths = .*/accepts_paths = true\nopens = ["docx", "xlsx"]/')"
package $test.scriptlet 1.0.0 spec:$'%post -p <lua>\nprint("scriptlet")'
package $test.scriptlet-sh 1.0.0 spec:$'%post\ntouch /tmp/appdeploy-test-scriptlet'
package $test.trigger 1.0.0 spec:$'%triggerin -p <lua> -- bash\nprint("trigger")'
package $test.filetrigger 1.0.0 spec:$'%filetriggerin -p <lua> -- /usr/lib\nprint("filetrigger")'
package $test.symlink 1.0.0 "resources/escape->/etc/passwd"
package $test.dotdot 1.0.0 "resources/up->../../../etc"
package $test.outside 1.0.0 /Applications/$test.hello/bin/hello=replacement
package $test.suid 1.0.0 bin/hello+4755
package $test.manifest 1.0.0 'manifest.json={"schemaVersion": 1}'
package $test.bundle 1.0.0 sbin/helper+755 lib/libbundle.so.1=lib lib64/libbundle64.so.1=lib64 plugins/platforms/libplugin.so=plugin \
    "qml/Bundle/qmldir=module Bundle" resources/images/a.png=png resources/sounds/a.ogg=ogg resources/fonts/a.ttf=ttf \
    "share/icons/icon.svg=<svg/>" share/translations/de.qm=qm share/data/x.txt=x
package $test.layout 1.0.0 "extras/x.txt=not a standard directory"
package $test.noclass 1.0.0 no-class

package $test.untrusted 1.0.0 key:untrusted
package $test.pub 1.0.0 key:untrusted publisher:untrusted
package $test.pub 2.0.0 key:untrusted publisher:untrusted
package $test.pub 3.0.0 key:rival publisher:rival
package $test.pubmismatch 1.0.0 key:rival publisher:untrusted
package $test.pubadmin 1.0.0 publisher:untrusted
package $test.unsigned 1.0.0 key:

# One with a byte near the end that is not what it was
source=$packages/signed/$test.hello-1.0.0-1.$processor.rpm
byte=$(tail -c 40 "$source" | od -An -N1 -tu1)
{
    head -c -40 "$source"
    printf "\\x$(printf %x $((byte ^ 255)))"
    tail -c 39 "$source"
} > "$packages/signed/$test.tampered-1.0.0-1.$processor.rpm"

for tag in app system untrusted rival; do
    echo "$tag ${key[$tag]}"
done > "$out/fingerprints.txt"
gpgconf --kill gpg-agent || true
echo "packages: $packages/signed"
