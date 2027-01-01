#!/bin/bash
# test-mooring.sh: tests Mooring. They need no root: fakeroot stands in for it, and the devices are made up.
source "$(dirname "$0")/../../../scripts/tests/checks.sh"
source=$root/userspace/mooring/mooring.c
compiler=${CC:-$(command -v clang clang-21 cc | head -n 1)}
flags=(-std=gnu11 -Wall -Wextra -Werror -g)
export MOORING_SYS=$work/sys MOORING_DEV=$work/dev LC_ALL=C

# fakeroot has to be loaded first, which the address checker doesn't allow, so that one is for the lists only
"$compiler" "${flags[@]}" -fsanitize=address,undefined -o mooring "$source"
"$compiler" "${flags[@]}" -DMOORING_TEST -o mooring-test "$source"

# A computer without any devices. device KIND MAJOR:MINOR NAME [KEY=VALUE...] adds one.
fresh()
{
    rm -rf sys dev message.*
    mkdir -p sys/dev/{char,block} dev
}
device()
{
    mkdir -p "sys/dev/$1/$2"
    printf '%s\n' "MAJOR=${2%:*}" "MINOR=${2#*:}" ${3:+"DEVNAME=$3"} "${@:4}" > "sys/dev/$1/$2/uevent"
}

# message ACTION NAME MAJOR:MINOR [SUBSYSTEM]: the command that gives Mooring this message of the kernel
message()
{
    local file=message.$1.${2//\//.}.$3
    printf '%s\0' "$1@/devices/x" "ACTION=$1" DEVPATH=/devices/x "SUBSYSTEM=${4:-misc}" \
        "MAJOR=${3%:*}" "MINOR=${3#*:}" "DEVNAME=$2" > "$file"
    echo "./mooring-test message < $file"
}

# after STEP...: what is in dev after these steps, such as "c 600 0:0 1:3 null". Errors are in the file errors.
after()
{
    fakeroot sh -c "$(printf '%s\n' "$@")
        find dev -mindepth 1 -printf '%y %m %U:%G ' -exec stat -c '%Hr:%Lr %n' {} \\;" 2> errors | sed 's, dev/, ,' | sort -k5
}
fill="./mooring-test fill"

# The devices of this computer, as Mooring lists them and as they are in /dev
./mooring list | cut -d' ' -f1,4- | sort > listed
(cd /dev && find . -xdev \( -type b -o -type c \) -print0 2> /dev/null | xargs -0 stat -c '%F %Hr:%Lr %n') |
    sed 's/^character special file/c/; s/^block special file/b/; s, \./, ,' | sort > real
check "a list of devices" test "$(wc -l < listed)" -gt 50
check "nothing in it that isn't in /dev" same "$(comm -23 listed real)" ""
# Files for drivers that aren't loaded yet are in /dev too. systemd makes them from the list of kernel modules.
sed '/^#/d' "/lib/modules/$(uname -r)/modules.devname" | cut -d' ' -f2 | cat - <(cut -d' ' -f3- listed) | sort > known
check "nothing is missing" same "$(cut -d' ' -f3- real | sort | comm -23 - known)" ""

fresh
device char 1:3 null DEVMODE=0666
device char 13:64 input/event0
device char 10:200 net/tun DEVMODE=0660 DEVUID=7 DEVGID=9
device block 253:0 vda
device char 99:0 "" # a device without a name has no file
check "names, numbers, modes and owners" same "$(after "$fill")" "d 755 0:0 0:0 input
c 600 0:0 13:64 input/event0
d 755 0:0 0:0 net
c 660 7:9 10:200 net/tun
c 666 0:0 1:3 null
b 600 0:0 253:0 vda"
check "no errors" same "$(< errors)" ""

fresh
device char 226:0 dri/card0
check "a second look keeps what udev changed" same \
    "$(after "$fill" "chmod 660 dev/dri/card0" "chown 0:44 dev/dri/card0" "$fill" | tail -n 1)" "c 660 0:44 226:0 dri/card0"
fresh
device char 5:1 console
check "a file with the wrong number is replaced" same "$(after "mknod dev/console c 1 3" "$fill")" "c 600 0:0 5:1 console"

fresh
number=0
for name in ../out /out a/../../out .. . a//b a/; do
    device char 60:$((number++)) "$name"
done
check "names that leave dev make no files" same "$(after "$fill")" ""
check "all seven are refused" same "$(grep -c refusing errors)" 7
check "and nothing is next to dev" absent out

fresh
check "new devices" same "$(after "$(message add bus/usb/001/002 189:1)" "$(message add sda 8:0 block)")" "d 755 0:0 0:0 bus
d 755 0:0 0:0 bus/usb
d 755 0:0 0:0 bus/usb/001
c 600 0:0 189:1 bus/usb/001/002
b 600 0:0 8:0 sda"
fresh
check "devices that go away" same \
    "$(after "$(message add bus/usb/001/002 189:1)" "$(message remove bus/usb/001/002 189:1)")" ""
fresh
check "a late goodbye doesn't remove the next device" same \
    "$(after "$(message add ttyUSB0 188:7)" "$(message remove ttyUSB0 188:0)")" "c 600 0:0 188:7 ttyUSB0"

fresh
put sys/devices/x/uevent
after "$(message add video0 81:0)" > found
check "a new device is announced again" same "$(< sys/devices/x/uevent)" add
fresh
put sys/devices/x/uevent
after "mknod dev/video0 c 81 0" "$(message add video0 81:0)" > found
check "one that has its file is not" same "$(< sys/devices/x/uevent)" ""

mkdir run
for time in first second; do
    check "the mark for udev, the $time time" ./mooring-test mark run
    check "without errors, the $time time" same "$(< said)" ""
    check "is a socket, the $time time" test -S run/udev/control
done

for words in "" fill nonsense; do
    code=0
    ./mooring $words > said 2>&1 || code=$?
    check "the words \"$words\" make no sense" same $code 2
done

finish
