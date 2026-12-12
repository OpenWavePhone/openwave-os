#!/usr/bin/env python3
import argparse
import collections
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_EXCLUDES = ("/Data", "/var", "/lost+found", "/run", "/tmp", "/proc", "/sys", "/dev",
                    "/etc/machine-id")
COMMANDS_PER_BATCH = 1500
BYTES_PER_BATCH = 256 << 20
LIST_LINE = re.compile(r"^/(\d+)/(\d+)/(\d+)/(\d+)/([^/]*)/(\d*)/$")
LABEL_LINE = re.compile(r'^security\.selinux \(\d+\) = "(.*)"$')
FAST_LINK_LINE = re.compile(r'^Fast link dest: "(.*)"$')
ALLOCATED_LINE = re.compile(r"^Allocated inode: \d+$")
Entry = collections.namedtuple("Entry", "path inode mode uid gid size")


class MergeError(Exception):
    pass


def require(condition, message):
    if not condition:
        raise MergeError(message)


def say(message):
    print(message, file=sys.stderr, flush=True)


def quote(value):
    require(all(ord(c) >= 32 and ord(c) != 127 for c in value),
            f"Unsafe path in debugfs command: {value!r}")
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def inside(path, prefixes):
    return any(path == item or path.startswith(item + "/") for item in prefixes)


def chunks(items, size):
    for start in range(0, len(items), size):
        yield items[start:start + size]


def size_batches(entries):
    group, total = [], 0
    for entry in entries:
        group.append(entry)
        total += entry.size
        if total >= BYTES_PER_BATCH or len(group) >= COMMANDS_PER_BATCH:
            yield group
            group, total = [], 0
    if group:
        yield group


def debugfs(image, commands, workdir, write=False):
    with tempfile.NamedTemporaryFile("w", encoding="utf-8", dir=workdir, suffix=".cmd",
                                     delete=False) as script:
        script.write("".join(command + "\n" for command in commands))
        script_name = script.name
    try:
        argv = ["debugfs"] + (["-w"] if write else ["-c"]) + ["-f", script_name, str(image)]
        proc = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, errors="replace")
    finally:
        os.unlink(script_name)
    require(proc.returncode == 0, f"debugfs failed on {image}")
    blocks = []
    for part in proc.stdout.split("debugfs: ")[1:]:
        blocks.append(part.split("\n")[1:])
    require(len(blocks) == len(commands),
            f"debugfs answered {len(blocks)} of {len(commands)} commands on {image}")
    return blocks


def walk(image, excludes, workdir):
    entries = {}
    pending = ["/"]
    while pending:
        found = []
        for group in chunks(pending, COMMANDS_PER_BATCH):
            blocks = debugfs(image, [f"ls -p {quote(directory)}" for directory in group], workdir)
            for directory, block in zip(group, blocks):
                for line in block:
                    text = line.strip()
                    if not text:
                        continue
                    match = LIST_LINE.match(text)
                    require(match, f"Unexpected listing line in {directory} of {image}: {text}")
                    inode, mode, uid, gid, name, size = match.groups()
                    if name in (".", ".."):
                        continue
                    path = directory.rstrip("/") + "/" + name
                    if inside(path, excludes):
                        continue
                    entry = Entry(path, int(inode), int(mode, 8), int(uid), int(gid),
                                  int(size) if size else 0)
                    entries[path] = entry
                    if stat.S_ISDIR(entry.mode):
                        found.append(path)
        pending = found
        say(f"  {image.name}: {len(entries)} entries")
    return entries


def read_labels(image, paths, workdir):
    labels = {}
    for group in chunks(paths, COMMANDS_PER_BATCH):
        blocks = debugfs(image, [f"ea_get {quote(path)} security.selinux" for path in group],
                         workdir)
        for path, block in zip(group, blocks):
            labels[path] = None
            for line in block:
                match = LABEL_LINE.match(line)
                if match:
                    labels[path] = match.group(1)
    return labels


def read_links(image, paths, workdir):
    targets = {}
    for group in chunks(paths, COMMANDS_PER_BATCH):
        blocks = debugfs(image, [f"stat {quote(path)}" for path in group], workdir)
        slow = []
        for path, block in zip(group, blocks):
            for line in block:
                match = FAST_LINK_LINE.match(line.strip())
                if match:
                    targets[path] = match.group(1)
            if path not in targets:
                slow.append(path)
        if slow:
            blocks = debugfs(image, [f"cat {quote(path)}" for path in slow], workdir)
            for path, block in zip(slow, blocks):
                text = "\n".join(block).rstrip("\n")
                targets[path] = text if text else None
    return targets


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def dump_batch(image, group, folder, workdir):
    commands = [f"dump {quote(entry.path)} {quote(str(folder / str(number)))}"
                for number, entry in enumerate(group)]
    debugfs(image, commands, workdir)
    for number, entry in enumerate(group):
        target = folder / str(number)
        require(target.is_file() and target.stat().st_size == entry.size,
                f"Could not extract {entry.path} from {image}")


def hash_files(image, entries, workdir):
    digests = {}
    done = 0
    for group in size_batches(entries):
        folder = Path(tempfile.mkdtemp(dir=workdir))
        try:
            dump_batch(image, group, folder, workdir)
            for number, entry in enumerate(group):
                digests[entry.path] = sha256_file(folder / str(number))
        finally:
            shutil.rmtree(folder)
        done += len(group)
        say(f"  {image.name}: hashed {done} of {len(entries)} files")
    return digests


def kind_name(mode):
    if stat.S_ISDIR(mode):
        return "directory"
    if stat.S_ISLNK(mode):
        return "symlink"
    if stat.S_ISREG(mode):
        return "file"
    return "special"


def make_plan(prod_image, new_image, prod_entries, new_entries, only, delete_removed, workdir):
    def selected(path):
        return not only or inside(path, only)

    prod_entries = {path: entry for path, entry in prod_entries.items() if selected(path)}
    new_entries = {path: entry for path, entry in new_entries.items() if selected(path)}
    say("Reading SELinux labels")
    prod_labels = read_labels(prod_image, sorted(prod_entries), workdir)
    new_labels = read_labels(new_image, sorted(new_entries), workdir)
    for path, entry in new_entries.items():
        if stat.S_ISREG(entry.mode) or stat.S_ISDIR(entry.mode) or stat.S_ISLNK(entry.mode):
            require(new_labels.get(path), f"The new image has no SELinux label on {path}")
    say("Reading symlinks")
    new_links = read_links(new_image, [path for path, entry in sorted(new_entries.items())
                                       if stat.S_ISLNK(entry.mode)], workdir)
    prod_links = read_links(prod_image, [
        path for path, entry in sorted(prod_entries.items())
        if stat.S_ISLNK(entry.mode) and path in new_entries
        and stat.S_ISLNK(new_entries[path].mode)], workdir)
    candidates = [new_entries[path] for path in sorted(new_entries)
                  if path in prod_entries
                  and stat.S_ISREG(new_entries[path].mode) and stat.S_ISREG(prod_entries[path].mode)
                  and new_entries[path].size == prod_entries[path].size
                  and new_entries[path].size > 0]
    say(f"Comparing the contents of {len(candidates)} files of equal size")
    prod_hashes = hash_files(prod_image, [prod_entries[entry.path] for entry in candidates], workdir)
    new_hashes = hash_files(new_image, candidates, workdir)
    plan = {"add": [], "update": [], "meta": [], "remove": [], "kept": [], "skipped": []}
    for path in sorted(new_entries):
        new = new_entries[path]
        old = prod_entries.get(path)
        kind = stat.S_IFMT(new.mode)
        if kind not in (stat.S_IFREG, stat.S_IFDIR, stat.S_IFLNK):
            plan["skipped"].append((path, "special file in the new image"))
            continue
        if kind == stat.S_IFLNK and not new_links.get(path):
            plan["skipped"].append((path, "could not read the symlink target"))
            continue
        if old is None:
            plan["add"].append((path, kind_name(new.mode)))
            continue
        if stat.S_IFMT(old.mode) != kind:
            if stat.S_ISDIR(old.mode):
                plan["skipped"].append((path, "production has a directory here"))
            else:
                plan["update"].append((path, f"production has a {kind_name(old.mode)}, "
                                             f"new is a {kind_name(new.mode)}"))
            continue
        changed = False
        if kind == stat.S_IFREG:
            changed = new.size != old.size or (new.size > 0 and
                                               prod_hashes[path] != new_hashes[path])
        elif kind == stat.S_IFLNK:
            changed = prod_links.get(path) != new_links.get(path)
        if changed:
            plan["update"].append((path, "content differs"))
            continue
        differences = []
        if old.mode != new.mode:
            differences.append(f"mode {old.mode & 0o7777:o} -> {new.mode & 0o7777:o}")
        if (old.uid, old.gid) != (new.uid, new.gid):
            differences.append(f"owner {old.uid}:{old.gid} -> {new.uid}:{new.gid}")
        if prod_labels.get(path) != new_labels.get(path):
            differences.append("SELinux label")
        if differences:
            plan["meta"].append((path, ", ".join(differences)))
    for path in sorted(prod_entries):
        if path in new_entries:
            continue
        entry = prod_entries[path]
        if delete_removed:
            plan["remove"].append((path, kind_name(entry.mode)))
        else:
            plan["kept"].append((path, kind_name(entry.mode)))
    return plan, new_entries, prod_entries, new_labels, new_links


def write_plan(plan, destination):
    titles = (("add", "ADD (new in the new image)"),
              ("update", "UPDATE (replaced by the new image's version)"),
              ("meta", "METADATA ONLY (mode, owner or SELinux label)"),
              ("remove", "REMOVE (only in production; --delete-removed was given)"),
              ("kept", "KEPT (only in production; left alone)"),
              ("skipped", "SKIPPED"))
    lines = []
    for key, title in titles:
        lines.append(f"== {title}: {len(plan[key])}")
        lines.extend(f"{path}\t{note}" for path, note in plan[key])
        lines.append("")
    destination.write_text("\n".join(lines), encoding="utf-8")
    return titles


def print_plan(plan, titles, destination):
    for key, title in titles:
        print(f"{title}: {len(plan[key])}")
        for path, note in plan[key][:25]:
            print(f"    {path}   [{note}]")
        if len(plan[key]) > 25:
            print(f"    ... {len(plan[key]) - 25} more")
    print(f"\nFull list: {destination}")


def label_bytes(label):
    require(label.endswith("\\000"), f"Unexpected label format: {label}")
    return label[:-4].encode() + b"\x00"


class Writer:
    def __init__(self, image, folder, workdir):
        self.image = image
        self.folder = folder
        self.workdir = workdir
        self.label_files = {}

    def label_file(self, label):
        if label not in self.label_files:
            target = self.folder / ("label-" + hashlib.sha256(label.encode()).hexdigest())
            target.write_bytes(label_bytes(label))
            self.label_files[label] = target
        return self.label_files[label]

    def metadata(self, entry, label, replace_label):
        target = quote(entry.path)
        commands = [(f"sif {target} mode 0{entry.mode:o}", True),
                    (f"sif {target} uid {entry.uid}", True),
                    (f"sif {target} gid {entry.gid}", True)]
        if replace_label:
            commands.append((f"ea_rm {target} security.selinux", False))
        commands.append((f"ea_set -f {quote(str(self.label_file(label)))} {target} security.selinux",
                         True))
        return commands

    def run(self, units):
        batches = []
        current = []
        for unit in units:
            if current and len(current) + len(unit) > COMMANDS_PER_BATCH:
                batches.append(current)
                current = []
            current.extend(unit)
        if current:
            batches.append(current)
        for group in batches:
            blocks = debugfs(self.image, [command for command, _ in group], self.workdir, write=True)
            errors = []
            for (command, critical), block in zip(group, blocks):
                if not critical:
                    continue
                for line in block:
                    text = line.strip()
                    if text and not ALLOCATED_LINE.match(text):
                        errors.append(f"{command}: {text}")
            require(not errors, "debugfs reported errors:\n" + "\n".join(errors[:15]))


def apply_plan(plan, prod_entries, new_entries, new_labels, new_links, new_image, output, workdir):
    folder = Path(tempfile.mkdtemp(dir=workdir))
    writer = Writer(output, folder, workdir)
    digests = {}
    try:
        changed = [path for path, _ in plan["add"] + plan["update"]]
        directories = [path for path in changed if stat.S_ISDIR(new_entries[path].mode)]
        links = [path for path in changed if stat.S_ISLNK(new_entries[path].mode)]
        files = [new_entries[path] for path in changed if stat.S_ISREG(new_entries[path].mode)]
        say(f"Writing {len(directories)} directories, {len(links)} symlinks, {len(files)} files")
        units = []
        for path in directories:
            unit = []
            if path in prod_entries:
                unit.append((f"rm {quote(path)}", False))
            unit.append((f"mkdir {quote(path)}", True))
            unit.extend(writer.metadata(new_entries[path], new_labels[path], False))
            units.append(unit)
        writer.run(units)
        units = []
        for path in links:
            parent, name = os.path.split(path)
            unit = [(f"cd {quote(parent)}", True)]
            if path in prod_entries:
                unit.append((f"rm {quote(name)}", False))
            unit.append((f"symlink {quote(name)} {quote(new_links[path])}", True))
            unit.extend(writer.metadata(new_entries[path], new_labels[path], False))
            units.append(unit)
        writer.run(units)
        done = 0
        for group in size_batches(files):
            batch = Path(tempfile.mkdtemp(dir=workdir))
            try:
                dump_batch(new_image, group, batch, workdir)
                units = []
                for number, entry in enumerate(group):
                    source = batch / str(number)
                    digests[entry.path] = sha256_file(source)
                    parent, name = os.path.split(entry.path)
                    unit = [(f"cd {quote(parent)}", True)]
                    if entry.path in prod_entries:
                        unit.append((f"rm {quote(name)}", False))
                    unit.append((f"write {quote(str(source))} {quote(name)}", True))
                    unit.extend(writer.metadata(entry, new_labels[entry.path], False))
                    units.append(unit)
                writer.run(units)
            finally:
                shutil.rmtree(batch)
            done += len(group)
            say(f"  wrote {done} of {len(files)} files")
        writer.run([writer.metadata(new_entries[path], new_labels[path], True)
                    for path, _ in plan["meta"]])
        removals = [path for path, _ in plan["remove"]]
        units = [[(f"rm {quote(path)}", False)] for path in removals
                 if not stat.S_ISDIR(prod_entries[path].mode)]
        units.extend([(f"rmdir {quote(path)}", False)]
                     for path in sorted(removals, key=len, reverse=True)
                     if stat.S_ISDIR(prod_entries[path].mode))
        writer.run(units)
    finally:
        shutil.rmtree(folder)
    return digests


def verify(plan, output, excludes, new_entries, new_labels, new_links, digests, workdir):
    say("Verifying the merged image")
    entries = walk(output, excludes, workdir)
    touched = [path for key in ("add", "update", "meta") for path, _ in plan[key]]
    labels = read_labels(output, touched, workdir)
    problems = []
    for path in touched:
        expected = new_entries[path]
        actual = entries.get(path)
        if actual is None:
            problems.append(f"missing: {path}")
            continue
        if (actual.mode, actual.uid, actual.gid) != (expected.mode, expected.uid, expected.gid):
            problems.append(f"mode or owner differs: {path}")
        if stat.S_ISREG(expected.mode) and actual.size != expected.size:
            problems.append(f"size differs: {path}")
        if labels.get(path) != new_labels[path]:
            problems.append(f"label differs: {path}")
    link_paths = [path for path in touched if stat.S_ISLNK(new_entries[path].mode)]
    actual_links = read_links(output, link_paths, workdir)
    problems.extend(f"symlink target differs: {path}" for path in link_paths
                    if actual_links.get(path) != new_links[path])
    file_entries = [entries[path] for path in touched
                    if path in entries and path in digests and stat.S_ISREG(entries[path].mode)]
    actual_hashes = hash_files(output, file_entries, workdir)
    problems.extend(f"content differs: {path}" for path in actual_hashes
                    if actual_hashes[path] != digests[path])
    return problems


def fsck_replay(image):
    proc = subprocess.run(["e2fsck", "-fy", str(image)], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace")
    require(proc.returncode < 4, f"e2fsck could not repair the copy:\n{proc.stdout[-2000:]}")


def preflight(prod, new, output, target_dir):
    for tool in ("debugfs", "e2fsck", "dumpe2fs", "cp"):
        require(shutil.which(tool), f"Missing tool: {tool}")
    require(prod.is_file(), f"Not a file: {prod}")
    require(new.is_file(), f"Not a file: {new}")
    require(prod != new, "The production and new images are the same file")
    if output is not None:
        require(not output.exists() and not output.is_symlink(), f"Refusing to overwrite: {output}")
        require(output not in (prod, new), "The output must be a new file")
    pattern = re.compile(rb"(?<![\w.-])" + re.escape(prod.name.encode()) + rb"(?![\w.-])")
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            command = (entry / "cmdline").read_bytes()
        except OSError:
            continue
        require(not (b"qemu" in command and pattern.search(command)),
                f"A VM seems to be using {prod.name}; shut it down first")
    header = subprocess.run(["dumpe2fs", "-h", str(new)], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True, errors="replace")
    require(header.returncode == 0, f"Cannot read {new}")
    require("needs_recovery" not in header.stdout,
            f"{new} needs journal recovery; run e2fsck on a copy of it first")
    needed = prod.stat().st_blocks * 512 + (3 << 30)
    require(shutil.disk_usage(target_dir).free > needed,
            f"Not enough free space in {target_dir}: about {needed >> 30} GB needed")


def parse_arguments():
    parser = argparse.ArgumentParser(
        description="Merge the system files of a new OpenWave image into a copy of the "
                    "production image, keeping /Data and /var.")
    parser.add_argument("production", help="the production image (never modified)")
    parser.add_argument("new", help="a freshly built image holding the new system files")
    parser.add_argument("output", nargs="?", help="where to write the merged copy (must not exist)")
    parser.add_argument("--plan", action="store_true",
                        help="only list what would change; write nothing permanent")
    parser.add_argument("--exclude", action="append", default=[], metavar="PATH",
                        help="also leave this path alone (repeatable)")
    parser.add_argument("--only", action="append", default=[], metavar="PATH",
                        help="merge only paths below this one (repeatable)")
    parser.add_argument("--delete-removed", action="store_true",
                        help="delete files that exist only in production (outside the excluded paths)")
    parser.add_argument("--workdir", default=str(ROOT / "out" / "merge-work"),
                        help="scratch folder (default: out/merge-work)")
    args = parser.parse_args()
    if not args.plan and not args.output:
        parser.error("give an OUTPUT image, or use --plan")
    for value in args.exclude + args.only:
        if not value.startswith("/"):
            parser.error(f"paths are absolute inside the image: {value}")
    return args


def main():
    args = parse_arguments()
    prod = Path(args.production).resolve()
    new = Path(args.new).resolve()
    output = Path(args.output).resolve() if args.output else None
    excludes = list(DEFAULT_EXCLUDES) + [value.rstrip("/") for value in args.exclude]
    only = [value.rstrip("/") for value in args.only]
    workdir = Path(args.workdir).resolve()
    workdir.mkdir(parents=True, exist_ok=True)
    target_dir = output.parent if output is not None else workdir
    if output is not None:
        target_dir.mkdir(parents=True, exist_ok=True)
    preflight(prod, new, output, target_dir)
    working = output if output is not None and not args.plan else workdir / f"plan-{os.getpid()}.img"
    try:
        say("Copying the production image (the original is not touched)")
        subprocess.run(["cp", "--reflink=auto", "--sparse=always", "--", str(prod), str(working)],
                       check=True)
        say("Replaying the copy's journal")
        fsck_replay(working)
        say("Reading the production copy")
        prod_entries = walk(working, excludes, workdir)
        say("Reading the new image")
        new_entries = walk(new, excludes, workdir)
        plan, new_entries, prod_entries, new_labels, new_links = make_plan(
            working, new, prod_entries, new_entries, only, args.delete_removed, workdir)
        destination = workdir / "merge-plan.txt"
        titles = write_plan(plan, destination)
        print_plan(plan, titles, destination)
        if args.plan:
            print("\nPlan only: nothing was written.")
            return 0
        digests = apply_plan(plan, prod_entries, new_entries, new_labels, new_links, new,
                             working, workdir)
        problems = verify(plan, working, excludes, new_entries, new_labels, new_links, digests,
                          workdir)
        check = subprocess.run(["e2fsck", "-fn", str(working)], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace")
        if check.returncode != 0:
            problems.append("e2fsck reported problems:\n" + check.stdout[-1500:])
        require(not problems, "Verification failed:\n" + "\n".join(problems[:20]))
        print(f"\nMerged image: {working}\nVerified. The production image was not modified.")
        return 0
    except (MergeError, subprocess.CalledProcessError, OSError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        if output is not None and not args.plan:
            print(f"The copy {output} is incomplete; do not use it.", file=sys.stderr)
        return 1
    finally:
        if args.plan and working.exists():
            working.unlink()


if __name__ == "__main__":
    sys.exit(main())
