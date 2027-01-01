#!/bin/bash
# test-openwave-pack.sh: makes keys and packages with openwave-pack. OPENWAVE_SDK can name another SDK than toolchain/.
# For what needs programs of the SDK, those of an x86_64 SDK run in qemu-x86_64 on other computers.
source "$(dirname "$0")/../../../../scripts/tests/checks.sh"
unset OPENWAVE_PASSPHRASE OPENWAVE_GNUPGHOME SOURCE_DATE_EPOCH
tool=$root/userspace/packer/openwave-pack/openwave-pack
sdk=${OPENWAVE_SDK:-$root/toolchain}
triple=${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}
export OPENWAVE_SDK=$work/sdk OPENWAVE_TARGET_TRIPLE=$triple
id=org.example.sample bundle=stage/Applications/org.example.sample
trap 'for keys in "$work"/keys*; do GNUPGHOME=$keys gpgconf --kill gpg-agent; done; rm -rf "$work"' EXIT

mkdir -p sdk/sysroot
if [[ ${triple%%-*} == "$(uname -m)" ]]; then
    ln -s "$sdk/sysroot/$triple" sdk/sysroot/
else
    mkdir -p "sdk/sysroot/$triple/lib64"
    ln -s "$sdk/sysroot/$triple"/usr "sdk/sysroot/$triple/"
    ln -s "$sdk/sysroot/$triple"/lib64/* "sdk/sysroot/$triple/lib64/"
    for loader in "sdk/sysroot/$triple"/lib64/ld-linux-*; do
        rm "$loader"
        program "$loader" "exec qemu-${triple%%-*} '$sdk/sysroot/$triple/lib64/${loader##*/}' \"\$@\""
    done
fi
target()
{
    local usr=$work/sdk/sysroot/$triple/usr loader=("$work/sdk/sysroot/$triple"/lib*/ld-linux-*)
    RPM_CONFIGDIR=$usr/lib/rpm "${loader[0]}" --library-path "$usr/lib:$usr/lib64:$usr/../lib64:$usr/../lib" "$usr/bin/$1" "${@:2}"
}

# A new application in the folder stage. stage SED-COMMAND changes its Application.toml.
stage()
{
    rm -rf stage
    mkdir -p $bundle/lib64
    put $bundle/Application.toml $'schema = 1\nid = "org.example.sample"\nname = "Sample 100%"\nversion = "1.2.0"\nkind = "application"\nexecutable = "bin/sample"
runtime = "openwave-qt"\n\n[sandbox]\nprofile = "standard"\n\n[permissions]\nrequest = []\n'
    program $bundle/bin/sample "exit 0"
    chmod 4775 $bundle/bin/sample
    put $bundle/share/icons/icon.svg '<svg xmlns="http://www.w3.org/2000/svg"/>'
    put $bundle/manifest.json '{}'
    [[ -z ${1:-} ]] || sed -i "$1" $bundle/Application.toml
}
with() { stage "$1"; "${@:2}"; }

check "the help" says "openwave-pack COMMAND" "$tool" --help
check "no command" refuses "which command" "$tool"
check "an unknown command" refuses "no command unpack" "$tool" unpack
check "an unknown option" refuses "no option --colour" "$tool" package --stage=stage --colour=red
check "no stage" refuses "package needs --stage" "$tool" package
check "no package to sign" refuses "needs a package" "$tool" sign --key=x

if [[ -f sdk/sysroot/$triple/usr/bin/rpmbuild ]]; then
    stage
    check "a package" same "$("$tool" package --stage=stage --output=out --license=MIT --release=3)" out/$id-1.2.0-3.noarch.rpm
    target rpm -qplv out/*.rpm > list 2> /dev/null
    check "has the application" holds list /Applications/$id/Application.toml
    check "without the manifest, which the device makes" lacks list manifest.json
    check "belongs to root" not grep -qv ' root  *root ' list
    check "has usual rights" same "$(cut -c1-10 list | sort -u | paste -sd' ')" "$(printf '%s\n' -rw-r--r-- -rwxr-xr-x drwxr-xr-x | sort | paste -sd' ')"
    check "has its name and license" same "$(target rpm -qp --qf '%{summary}|%{license}|%{release}' out/*.rpm 2> /dev/null)" "Sample 100%|MIT|3"
    "$tool" package --stage=stage/Applications/$id > said
    check "a bundle itself as the stage, and this folder" test -f $id-1.2.0-1.noarch.rpm
    for folder in one two; do
        SOURCE_DATE_EPOCH=1700000000 "$tool" package --stage=stage --output=$folder > said
    done
    check "the same package twice" cmp one/*.rpm two/*.rpm
    cp "$(readlink -f "sdk/sysroot/$triple/usr/bin/rpmbuild")" $bundle/bin/program
    check "a program for the phone's processor" says ".${triple%%-*}.rpm" "$tool" package --stage=stage --output=out

    check "a wrong id" with '/^id/s/org.example.//' refuses "\"sample\" is not a valid application id" "$tool" package --stage=stage
    check "another id than the folder's" with '/^id/s/sample/other/' refuses "but Application.toml says org.example.other" "$tool" package --stage=stage
    check "a wrong version" with 's/1.2.0/1.2-beta/' refuses "must be numbers separated by dots" "$tool" package --stage=stage
    check "no version" with '/^version/d' refuses 'needs "version"' "$tool" package --stage=stage
    check "a broken Application.toml" with 's/^name = "/name = /' refuses "Application.toml: line 3" "$tool" package --stage=stage
    stage
    put $bundle/share/100% x
    check "a file name that RPM can't take" refuses "unsupported character in file name: /Applications/$id/share/100%" "$tool" package --stage=stage
    rm $bundle/share/100%
    mkfifo $bundle/share/pipe
    check "a pipe" refuses "not a regular file" "$tool" package --stage=stage
    check "an empty stage" refuses "exactly one Applications/<id>/ bundle (found 0)" "$tool" package --stage=links
    put system/System/Applications/com.openwave.sample/Application.toml
    check "a system bundle" refuses "system bundle (com.openwave.sample)" "$tool" package --stage=system
    check "why there is no package of it" holds errors "cannot be packaged"
    stage
    check "no packager in the SDK" refuses "rpmbuild is not installed in" env OPENWAVE_TARGET_TRIPLE=other "$tool" package --stage=stage
else
    echo "skipped: packages, as there is no rpmbuild in $sdk/sysroot/$triple"
fi

if command -v gpg > /dev/null; then
    check "a key" "$tool" keygen --name="Publisher" --email=p@example.org --gnupghome=keys --expire=1d --no-passphrase --public-key=key.asc
    key=$(sed -n 's/^key //p' said)
    check "its public half" holds key.asc "BEGIN PGP PUBLIC KEY BLOCK"
    check "nothing else in it" same "$(head -n 1 key.asc)" "-----BEGIN PGP PUBLIC KEY BLOCK-----"
    check "its folder is private" same "$(stat -c %a keys)" 700
    check "a passphrase needs a terminal" refuses "no terminal to ask" "$tool" keygen --name=A --email=a@example.org --gnupghome=keys < /dev/null
    OPENWAVE_PASSPHRASE="correct horse" "$tool" keygen --name="Guarded" --email=g@example.org --gnupghome=keys2 --public-key=guarded.asc > said
    guarded=$(sed -n 's/^key //p' said)
    check "a second key with the same name" refuses "gpg failed" "$tool" keygen --name=Publisher --email=p@example.org --gnupghome=keys --no-passphrase
    check "what could be wrong with gpg" holds errors diagnostics:
fi

if [[ -n ${key:-} && -f sdk/sysroot/$triple/usr/bin/rpmsign && -f sdk/sysroot/$triple/usr/bin/appdeploy-check ]]; then
    package=new/$id-1.2.0-1.noarch.rpm
    "$tool" package --stage=stage --output=new > said
    check "the device's check of a package without a signature" says "embedded signature none" "$tool" check $package
    check "passes" "$tool" check $package
    check "signing" says "signed $package" "$tool" sign --key=$key --gnupghome=keys $package
    "$tool" check $package --trust-key=key.asc > report
    short=${key: -16}
    check "a signature" holds report "Key ID ${short,,}"
    check "of a known key" holds report "signature application"
    "$tool" check $package > report
    check "of an unknown key" holds report "signed, but not by an installed application key"
    mkdir changed
    { head -c -20 $package; printf '\377\377\377'; tail -c 17 $package; } > changed/$id.rpm
    check "a changed package" not "$tool" check changed/$id.rpm --trust-key=key.asc
    check "the worst result of two" not "$tool" check changed/$id.rpm $package

    check "a key with a passphrase needs a terminal" refuses "there is no terminal" "$tool" sign --key=$guarded --gnupghome=keys2 $package < /dev/null
    put wrong $'not the passphrase\n'
    check "a wrong passphrase" refuses "rpmsign failed" "$tool" sign --key=$guarded --gnupghome=keys2 --passphrase-file=wrong $package
    put right $'correct horse\n'
    check "a passphrase in a file" "$tool" sign --key=$guarded --gnupghome=keys2 --passphrase-file=right $package
    check "a passphrase in the environment" env OPENWAVE_PASSPHRASE="correct horse" "$tool" sign --key=$guarded --gnupghome=keys2 $package
    check "leaves the signature of that key" "$tool" check $package --trust-key=guarded.asc

    check "all in one step" "$tool" build --stage=stage --output=built --key=$key --gnupghome=keys
    cp said report
    check "a first installation" holds report "signature publisher"
    check "names the publisher" holds report "Publisher <p@example.org>"
    target rpm -qpl built/*.rpm > list 2> /dev/null
    check "with the publisher's key in the package" holds list /Applications/$id/share/openwave/publisher.asc
    check "without a key" says "signature untrusted" "$tool" build --stage=stage --output=built
    check "a key that isn't there" refuses "is not in" "$tool" build --stage=stage --key=0123456789ABCDEF --gnupghome=keys
    rm -r stage/Applications/*
    mkdir -p stage/Applications/com.openwave.mine
    put stage/Applications/com.openwave.mine/Application.toml $'schema = 1\nid = "com.openwave.mine"\nname = "Mine"\nversion = "1"\nkind = "library"\n'
    check "an id of the system, which the device refuses" not "$tool" build --stage=stage --output=mine
else
    echo "skipped: signatures, as gpg, rpmsign or appdeploy-check are missing"
fi

finish
