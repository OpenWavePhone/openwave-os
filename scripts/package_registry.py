"""The package registry: packaging/packages.json plus any extra registries.

Extra registries are named by OPENWAVE_PACKAGE_REGISTRIES (colon separated). They use the same format,
may only add packages, and resolve the relative paths of their packages against their own directory,
so a package that lives outside this tree can be built and installed with the others.
"""
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load():
    registry = json.loads((ROOT / 'packaging/packages.json').read_text())
    for entry in filter(None, os.environ.get('OPENWAVE_PACKAGE_REGISTRIES', '').split(':')):
        path = Path(entry).resolve(strict=True)
        extra = json.loads(path.read_text())
        for name, package in extra['packages'].items():
            if name in registry['packages']:
                raise SystemExit(f'{path}: redefines the package {name}')
            package['spec'] = str(path.parent / package['spec'])
            package['build']['path'] = str(path.parent / package['build']['path'])
            registry['packages'][name] = package
    return registry
