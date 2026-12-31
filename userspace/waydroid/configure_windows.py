#!/usr/bin/python3.14 -I
import configparser
import math
import os
import re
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
# Set to phoc in waydroid.service when phoc draws the windows.
BACKEND = 'OPENWAVE_DISPLAY_BACKEND'
# Ocean's measurements for a phone's screen, and the height of its status bar in them.
SHELL_WIDTH, SHELL_HEIGHT, STATUS_BAR = 768, 1366, 70


def screen_size(outputs=Path('/sys/class/drm')):
    """The resolution of the first connected screen, or None."""
    for output in sorted(outputs.glob('card*-*')):
        try:
            if (output / 'status').read_text().strip() != 'connected':
                continue
            # The kernel lists the mode the screen prefers first.
            mode = re.match(r'(\d+)x(\d+)', (output / 'modes').read_text())
        except OSError:
            continue
        if mode and int(mode[1]) and int(mode[2]):
            return int(mode[1]), int(mode[2])
    return None


def phoc_scale(screen):
    """The scale phoc uses for this screen, see userspace/phoc/phoc.ini and patches/phoc/scale-to-fit.patch."""
    fit = 2 * min(screen[0] / SHELL_WIDTH, screen[1] / SHELL_HEIGHT)
    return max(math.floor(20 * fit + 0.5), 1) / 20


def window_properties(screen, scale):
    """Make Android's window as large as the room below the status bar, and its text as large as without phoc."""
    # Waydroid multiplies the size by the scale again to get pixels. Rounded up, so that no line of the screen stays black.
    width, height = (math.ceil(length / scale - 0.001) for length in screen)
    shell = min(width / SHELL_WIDTH, height / SHELL_HEIGHT)
    properties = dict(PROPERTIES)
    properties['persist.waydroid.width'] = str(width)
    properties['persist.waydroid.height'] = str(height - round(STATUS_BAR * shell))
    properties['ro.sf.lcd_density'] = str(round(int(properties['ro.sf.lcd_density']) * shell * scale))
    return tuple(properties.items())


def wanted_properties(environment=os.environ, screen=screen_size):
    """Without phoc, the window follows the shell and can turn with the screen."""
    size = screen() if environment.get(BACKEND) == 'phoc' else None
    return window_properties(size, phoc_scale(size)) if size else PROPERTIES


def _replace(path, text):
    temporary = path.with_name(path.name + '.openwave-new')
    with open(temporary, 'x') as stream:
        stream.write(text)
        stream.flush()
        os.fsync(stream.fileno())
    os.chmod(temporary, path.stat().st_mode & 0o777)
    os.replace(temporary, path)


def configure_cfg(text, properties=PROPERTIES):
    config = configparser.ConfigParser()
    config.read_string(text)
    if not config.has_section('waydroid'):
        raise ValueError('waydroid.cfg has no [waydroid] section; not initialized')
    if not config.has_section('properties'):
        config.add_section('properties')
    legacy = config.get('waydroid', 'images_path', fallback=None) in LEGACY_IMAGES
    if not legacy and all(config.get('properties', key, fallback=None) == value for key, value in properties):
        return None
    if legacy:
        config.set('waydroid', 'images_path', IMAGES)
    for key, value in properties:
        config.set('properties', key, value)
    from io import StringIO
    output = StringIO()
    config.write(output)
    return output.getvalue()


def configure_prop(text, properties=PROPERTIES):
    lines = text.splitlines()
    keys = tuple(key + '=' for key, _ in properties)
    kept = [line for line in lines if not line.startswith(keys)]
    wanted = kept + [f'{key}={value}' for key, value in properties]
    return None if lines == wanted else '\n'.join(wanted) + '\n'


def main():
    if len(sys.argv) != 1 or os.getuid() or os.geteuid():
        print('configure-windows requires root and no arguments', file=sys.stderr)
        return 126
    properties = wanted_properties()
    for name, transform in (('waydroid.cfg', configure_cfg), ('waydroid_base.prop', configure_prop)):
        path = ROOT / name
        if path.is_symlink() or not path.is_file():
            print(f'configure-windows: {path} is missing or not a regular file', file=sys.stderr)
            return 1
        updated = transform(path.read_text(), properties)
        if updated is not None:
            _replace(path, updated)
    print('Waydroid per-application windows requested: '
          + ', '.join(f'{key}={value}' for key, value in properties))
    return 0


if __name__ == '__main__':
    sys.exit(main())
