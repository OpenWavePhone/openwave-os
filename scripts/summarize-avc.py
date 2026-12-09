#!/usr/bin/env python3
import collections
import re
import sys

pattern = re.compile(r'avc:  denied  \{ ([^}]*) \} for (.*?)scontext=\S*?:\S*?:([a-z_0-9]+):s0 tcontext=\S*?:\S*?:([a-z_0-9]+):s0 tclass=([a-z_0-9]+)')
comm = re.compile(r'comm="([^"]*)"')
path = re.compile(r'(?:path|name)="([^"]*)"')
groups = collections.defaultdict(lambda: [set(), set(), set()])
for line in open(sys.argv[1], errors='replace'):
    match = pattern.search(line)
    if not match:
        continue
    permissions, rest, source, target, tclass = match.groups()
    entry = groups[(source, target, tclass)]
    entry[0].update(permissions.split())
    for found in comm.findall(rest):
        entry[1].add(found)
    for found in path.findall(rest):
        entry[2].add(found)
for (source, target, tclass), (permissions, commands, paths) in sorted(groups.items()):
    print(f'{source} -> {target} : {tclass} {{ {" ".join(sorted(permissions))} }} <{",".join(sorted(commands))}> {" ".join(sorted(paths))[:90]}')
