#!/bin/bash
# phone-telephony.sh: compiles oFono, the plugin that reaches the modem through Android's radio service, the libraries that it
# needs, and our plugin for the call history. All of it goes into the Phone app's folder.
source "$(dirname "$0")/functions.sh"
read_options "source-root sysroot sdk triple service work output stamp depfile path+ jobs?" "$@"

bundle=System/Applications/com.openwave.phone
libraries=(libglibutil libgbinder libgbinder-radio libmce-glib)
sources=("${libraries[@]}" mce-dev ofono ofono-binder-plugin)
for name in "${sources[@]}"; do
    [[ -d ${option[source-root]}/$name ]] || fail "$name is missing in ${option[source-root]}"
done
third_party=$(realpath "${option[source-root]}") sysroot=$(realpath "${option[sysroot]}") sdk=$(realpath "${option[sdk]}")
service=$(realpath "${option[service]}") work=$(realpath -m "${option[work]}") output=$(realpath -m "${option[output]}")
stage=$work/stage pc=$work/pc src=$work/src jobs=${option[jobs]:-4}

compiler="$sdk/bin/clang --target=${option[triple]} --sysroot=$sysroot -Wno-unused-command-line-argument"
compiler+=" -Wl,-rpath-link=$stage/usr/lib64 -Wl,-rpath,/$bundle/lib64"
unset PKG_CONFIG_SYSROOT_DIR PKG_CONFIG_PATH
export PKG_CONFIG_LIBDIR=$pc PATH=$work/tools:$sdk/bin:$PATH
for folder in ${option[path]}; do
    PATH+=:$(realpath -m "$folder")
done

# in_folder FOLDER LOG COMMAND...
in_folder()
{
    (cd "$1" && logged "$work/$2.log" "${@:3}")
}

# The .pc files of a tree, changed so that pkg-config finds the files in that tree
relocate()
{
    local file
    for file in "$1"/*.pc; do
        sed "s|=/usr|=$2/usr|g; s|=/$bundle|=$2/$bundle|g" "$file" > "$pc/${file##*/}"
    done
}

relocate_stage()
{
    relocate "$stage/usr/lib64/pkgconfig" "$stage"
    relocate "$stage/$bundle/lib64/pkgconfig" "$stage"
}

# compile LOG FOLDER "TARGETS" INSTALL-TARGET [SETTING...]
compile()
{
    local settings=("CC=$compiler" "LD=$compiler" STRIP=llvm-strip LIBDIR=/usr/lib64 "${@:5}")
    in_folder "$2" "$1" make "-j$jobs" $3 "${settings[@]}"
    in_folder "$2" "$1" make "$4" "DESTDIR=$stage" "${settings[@]}"
    relocate_stage
}

build()
{
    local name patch radio=$src/ofono-binder-plugin ofono=$src/ofono
    rm -rf -- "$work"
    mkdir -p "$stage" "$pc" "$work/tools" "$src"
    # Some libraries call plain "strip". This computer's own one only knows its own architecture.
    ln -s "$sdk/bin/llvm-strip" "$work/tools/strip"
    relocate "$sysroot/usr/lib64/pkgconfig" "$sysroot"
    relocate "$sysroot/usr/share/pkgconfig" "$sysroot"

    for name in "${libraries[@]}" ofono-binder-plugin; do
        cp -a "$third_party/$name" "$src/$name"
    done
    cp -a "$third_party/ofono/ofono" "$ofono"
    for patch in "$service"/binder-*.patch; do
        in_folder "$radio" ofono-binder-plugin patch -p1 --no-backup-if-mismatch -i "$patch"
    done
    for patch in "$service"/ofono-*.patch; do
        in_folder "$ofono" ofono patch -p1 --no-backup-if-mismatch -i "$patch"
    done

    compile libglibutil "$src/libglibutil" "release pkgconfig" install-dev
    compile libgbinder "$src/libgbinder" "release pkgconfig" install-dev
    compile libgbinder-radio "$src/libgbinder-radio" "release pkgconfig" install-dev
    compile libmce-glib "$src/libmce-glib" "release pkgconfig" install-dev "CC=$compiler -I$third_party/mce-dev/include"

    in_folder "$ofono" ofono ./bootstrap
    in_folder "$ofono" ofono ./configure "--host=${option[triple]%%-*}-openwave-linux-gnu" "--build=$(cc -dumpmachine)" \
        --prefix=/usr "--libdir=/$bundle/lib64" "--sbindir=/$bundle/sbin" --sysconfdir=/etc --localstatedir=/var \
        --with-systemdunitdir=/usr/lib/systemd/system --with-dbusconfdir=/usr/share "CC=$compiler" \
        'DBUS_GLIB_CFLAGS= ' 'DBUS_GLIB_LIBS= ' --disable-static --disable-udev --disable-bluetooth --disable-tools \
        --disable-test --disable-dundee --disable-rilmodem --disable-isimodem --disable-qmimodem --disable-phonesim \
        --disable-cdmamodem --disable-atmodem --disable-provision --disable-upower --disable-mbimmodem --disable-ell \
        --disable-sailfish-bt --disable-sailfish-pushforwarder --disable-sailfish-access --disable-sailfish-debuglog \
        --disable-sailfish-provision
    in_folder "$ofono" ofono make "-j$jobs" noinst_PROGRAMS=
    in_folder "$ofono" ofono make install "DESTDIR=$stage" noinst_PROGRAMS=
    relocate_stage

    in_folder "$ofono" openwave-history $compiler -shared -fPIC -O2 -Wall -Wextra -Werror -Wno-unused-parameter '-DVERSION="1.0"' \
        "-I$ofono" "-I$ofono/include" -o "$work/openwave-history.so" "$service/openwave-history.c" \
        $(pkg-config --cflags --libs glib-2.0 dbus-1)
    compile binder-plugin-library "$radio/lib" "release pkgconfig" install-dev
    compile binder-plugin "$radio" release install "PLUGINDIR=$bundle/lib64/ofono/plugins"
}

# place FILE TO [MODE]: a program or library without its debug information
place()
{
    install -D -m "${3:-644}" "$1" "$2"
    logged "$work/strip.log" "$sdk/bin/llvm-strip" --strip-unneeded "$2"
}

assemble()
{
    local app=$output/$bundle file name notice
    rm -rf -- "$output"
    for file in "$stage"/usr/lib64/lib*.so*; do
        [[ -f $file && ! -L $file ]] || continue
        name=$("$sdk/bin/llvm-readelf" -d "$file" | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p')
        place "$file" "$app/lib64/${name:-${file##*/}}"
    done
    place "$stage/$bundle/sbin/ofonod" "$app/sbin/ofonod" 755
    place "$stage/$bundle/lib64/ofono/plugins/binderplugin.so" "$app/lib64/ofono/plugins/binderplugin.so"
    place "$work/openwave-history.so" "$app/lib64/ofono/plugins/openwave-history.so"
    for name in "${sources[@]}"; do
        file=$third_party/$name
        [[ $name != ofono ]] || file+=/ofono
        for notice in "$file"/{COPYING,LICENSE}; do
            [[ ! -f $notice ]] || install -D -m 644 "$notice" "$app/share/data/licenses/$name/${notice##*/}"
        done
    done
    install -D -m 644 "$service/ofono.service" "$output/usr/lib/systemd/system/ofono.service"
    install -D -m 644 "$service/ofono.conf" "$output/usr/share/dbus-1/system.d/ofono.conf"
    mkdir "$output/usr/lib/systemd/system/multi-user.target.wants"
    ln -s ../ofono.service "$output/usr/lib/systemd/system/multi-user.target.wants/ofono.service"
}

build
assemble
find "${sources[@]/#/$third_party/}" "$service" -name .git -prune -o -xtype f -print0 \
    | xargs -0 realpath -z | write_depfile "${option[depfile]}" "${option[stamp]}"
mkdir -p "$(dirname "${option[stamp]}")"
echo built > "${option[stamp]}"
