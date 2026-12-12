#!/usr/bin/python3.14 -I
import os
import re
import sys

HELPER = '/Applications/org.openwave.androidsupport/libexec/openwave-waydroid/waydroid-mount'
ROOT = '/var/lib/waydroid'
ROOTFS = ROOT + '/rootfs'
VENDOR = ROOTFS + '/vendor'
STORES = {'/Applications/org.openwave.androidsupport/images': 'preinstalled',
          ROOT + '/images': 'persistent'}
OVERLAY_OPTIONS = {
    ROOTFS: ('ro,lowerdir={0}/overlay:{1},upperdir={0}/overlay_rw/system,'
             'workdir={0}/overlay_work/system,xino=off').format(ROOT, ROOTFS),
    VENDOR: ('ro,lowerdir={0}/overlay/vendor:{1},upperdir={0}/overlay_rw/vendor,'
             'workdir={0}/overlay_work/vendor,xino=off').format(ROOT, VENDOR),
}
HOST_BINDS = {
    ('/vendor/lib/egl', VENDOR + '/lib/egl'): 'egl32',
    ('/vendor/lib64/egl', VENDOR + '/lib64/egl'): 'egl64',
    ('/odm', ROOTFS + '/odm_extra'): 'odm',
    ('/vendor/odm', ROOTFS + '/odm_extra'): 'vendor-odm',
}
UNMOUNT = {
    ROOTFS: {'overlay': '--unoverlay-system', 'erofs': '--unmount-system',
             'ext4': '--unmount-system'},
    VENDOR: {'overlay': '--unoverlay-vendor', 'ext4': '--unmount-vendor'},
    VENDOR + '/waydroid.prop': {'tmpfs': '--unbind-prop'},
}
_ESCAPE = re.compile(r'\\([0-7]{3})')


class Refused(Exception):
    pass


def _image(source, destination):
    directory, _, name = source.rpartition('/')
    store = STORES.get(directory)
    if store and (name, destination) == ('system.img', ROOTFS):
        return ['--mount-system', store]
    if store and (name, destination) == ('vendor.img', VENDOR):
        return ['--mount-vendor', store]
    raise Refused('not an approved Android image and mountpoint')


def top_mounts(mountinfo):
    top = {}
    for line in mountinfo.splitlines():
        fields, separator, tail = line.partition(' - ')
        fields = fields.split()
        if not separator or len(fields) < 5 or not tail.split():
            continue
        point = _ESCAPE.sub(lambda m: chr(int(m.group(1), 8)), fields[4])
        top[point] = tail.split()[0]
    return top


def translate(name, argv, mountinfo, odm_is_mountpoint=False):
    if name == 'mount':
        if len(argv) == 4 and argv[:2] == ['-o', 'ro']:
            return _image(argv[2], argv[3])
        if len(argv) == 6 and argv[:2] == ['-t', 'overlay'] and argv[2] == '-o' \
                and argv[4] == 'overlay' and OVERLAY_OPTIONS.get(argv[5]) == argv[3]:
            return ['--overlay-system' if argv[5] == ROOTFS else '--overlay-vendor']
        if len(argv) == 4 and argv[:2] == ['-o', 'bind']:
            source, destination = argv[2], argv[3]
            if (source, destination) == (ROOT + '/waydroid.prop', VENDOR + '/waydroid.prop'):
                return ['--bind-prop']
            if (source, destination) in HOST_BINDS:
                return ['--bind-' + HOST_BINDS[(source, destination)]]
        raise Refused('mount command line is not one of the approved Waydroid operations')
    if name == 'umount':
        if len(argv) != 1:
            raise Refused('only a plain umount of one approved mountpoint is supported')
        point = argv[0]
        if point in (VENDOR + '/lib/egl', VENDOR + '/lib64/egl'):
            return ['--unbind-' + ('egl32' if point.endswith('/lib/egl') else 'egl64')]
        if point == ROOTFS + '/odm_extra':
            return ['--unbind-' + ('odm' if odm_is_mountpoint else 'vendor-odm')]
        kinds = UNMOUNT.get(point)
        fstype = top_mounts(mountinfo).get(point)
        if not kinds or fstype not in kinds:
            raise Refused('not an approved Waydroid mountpoint, or unexpected filesystem')
        return [kinds[fstype]]
    raise Refused('unknown command name')


def main():
    name = os.path.basename(sys.argv[0])
    try:
        with open('/proc/self/mountinfo') as stream:
            mountinfo = stream.read()
        operation = translate(name, sys.argv[1:], mountinfo, os.path.ismount('/odm'))
    except (Refused, OSError) as error:
        print(f'openwave-waydroid {name}: refused {sys.argv[1:]}: {error}', file=sys.stderr)
        return 1
    os.execv(HELPER, [HELPER, *operation])


if __name__ == '__main__':
    sys.exit(main())
