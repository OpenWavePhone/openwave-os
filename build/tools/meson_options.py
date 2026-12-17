import argparse
import re
import sys
from pathlib import Path

PATTERN = re.compile(r"option\('([^']+)',\s*type\s*:\s*'feature',\s*value\s*:\s*'auto'")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', required=True)
    parser.add_argument('--module', action='append', default=[])
    parser.add_argument('--exclude', action='append', default=[])
    parser.add_argument('--value', default='disabled')
    arguments = parser.parse_args()
    for module in arguments.module:
        path = Path(arguments.root) / module / 'meson.options'
        if not path.is_file():
            sys.exit(f'{path} is missing')
        for name in PATTERN.findall(path.read_text()):
            if name not in arguments.exclude:
                print(f'-D{module}:{name}={arguments.value}')


if __name__ == '__main__':
    main()
