# target.sh: for tests that compile programs for OpenWave and start them on this computer. They source it after checks.sh.
# It takes the SDK in toolchain/, or the one of OPENWAVE_SDK, OPENWAVE_TARGET_TRIPLE and OPENWAVE_SYSROOT.
sdk=${OPENWAVE_SDK:-$root/toolchain}
triple=${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}
sysroot=${OPENWAVE_SYSROOT:-$sdk/sysroot/$triple}
libraries=$sysroot/usr/lib64:$sysroot/usr/lib:$sysroot/lib64:$sysroot/lib
for loader in "$sysroot"/lib64/ld-linux-x86-64.so.2 "$sysroot"/lib/ld-linux-aarch64.so.1; do
    [[ ! -f $loader ]] || break
done
if ! "$sdk/bin/clang" --version > /dev/null 2>&1 || ! "$loader" --version > /dev/null 2>&1; then
    echo "The SDK in $sdk ($triple) doesn't work on this computer. OPENWAVE_SDK, OPENWAVE_TARGET_TRIPLE and OPENWAVE_SYSROOT name another one."
    exit 1
fi

# The headers of OpenWave's own libraries, where programs look for them, and the source of the two that most services use
mkdir -p include/OpenWave
ln -sf "$root"/userspace/sdk/*/{,include/OpenWave/}*.h include/OpenWave/
identity=$root/userspace/sdk/libopenwave-identity/OpenWaveIdentity.c xml=$root/userspace/sdk/libopenwave-xml/OpenWaveXml.c

# packages NAME...: the compiler's words for these packages of the SDK
packages()
{
    PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR=$sysroot PKG_CONFIG_LIBDIR=$sysroot/usr/lib64/pkgconfig:$sysroot/usr/share/pkgconfig \
        pkg-config --cflags --libs "$@"
}

# compile PROGRAM "PACKAGES" WORDS...: the program finds the SDK's libraries by itself. With for_image=yes it looks for them where
# they are in OpenWave's image.
compile()
{
    local words=() places=("-Wl,--dynamic-linker=$loader" "-Wl,-rpath,$libraries")
    places+=("-DOPENWAVE_DBUS_INTERFACE_DIR=\"$root/userspace/dbus/interfaces\"")
    [[ ${for_image:-} != yes ]] || places=(-Wl,-rpath,/usr/lib64:/usr/lib)
    [[ -z $2 ]] || read -ra words <<< "$(packages $2)"
    [[ " ${*:3} " != *".cpp "* ]] || words+=(-lc++ -lc++abi -lunwind)
    "$sdk/bin/clang" "--target=$triple" "--sysroot=$sysroot" -O2 -ffunction-sections -fdata-sections \
        -D_GNU_SOURCE -Wno-macro-redefined -I "$work/include" "${@:3}" "${words[@]}" -Wl,--gc-sections -Wl,--disable-new-dtags "${places[@]}" -o "$1"
}
