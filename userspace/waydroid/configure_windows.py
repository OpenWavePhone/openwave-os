#!/usr/bin/python3.14 -I
import configparser
import os
import sys
from pathlib import Path

ROOT = Path('/var/lib/waydroid')
IMAGES = '/Applications/org.openwave.androidsupport/images'
LEGACY_IMAGES = ('/usr/share/waydroid-extra/images', '/etc/waydroid-extra/images')
PROPERTIES = (('persist.waydroid.multi_windows', 'false'),
              ('persist.waydroid.width', ''),
              ('persist.waydroid.height', ''),
              ('ro.setupwizard.mode', 'DISABLED'),
              ('ro.sf.lcd_density', '320'))


def _replace(path, text):
    temporary = path.with_name(path.name + '.openwave-new')
    with open(temporary, 'x') as stream:
        stream.write(text)
        stream.flush()
        os.fsync(stream.fileno())
    os.chmod(temporary, path.stat().st_mode & 0o777)
    os.replace(temporary, path)


def configure_cfg(text):
    config = configparser.ConfigParser()
    config.read_string(text)
    if not config.has_section('waydroid'):
        raise ValueError('waydroid.cfg has no [waydroid] section; not initialized')
    if not config.has_section('properties'):
        config.add_section('properties')
    legacy = config.get('waydroid', 'images_path', fallback=None) in LEGACY_IMAGES
    if not legacy and all(config.get('properties', key, fallback=None) == value for key, value in PROPERTIES):
        return None
    if legacy:
        config.set('waydroid', 'images_path', IMAGES)
    for key, value in PROPERTIES:
        config.set('properties', key, value)
    from io import StringIO
    output = StringIO()
    config.write(output)
    return output.getvalue()


def configure_prop(text):
    lines = text.splitlines()
    keys = tuple(key + '=' for key, _ in PROPERTIES)
    kept = [line for line in lines if not line.startswith(keys)]
    wanted = kept + [f'{key}={value}' for key, value in PROPERTIES]
    return None if lines == wanted else '\n'.join(wanted) + '\n'


def main():
    if len(sys.argv) != 1 or os.getuid() or os.geteuid():
        print('configure-windows requires root and no arguments', file=sys.stderr)
        return 126
    for name, transform in (('waydroid.cfg', configure_cfg), ('waydroid_base.prop', configure_prop)):
        path = ROOT / name
        if path.is_symlink() or not path.is_file():
            print(f'configure-windows: {path} is missing or not a regular file', file=sys.stderr)
            return 1
        updated = transform(path.read_text())
        if updated is not None:
            _replace(path, updated)
    print('Waydroid per-application windows requested: '
          + ', '.join(f'{key}={value}' for key, value in PROPERTIES))
    return 0


if __name__ == '__main__':
    sys.exit(main())
