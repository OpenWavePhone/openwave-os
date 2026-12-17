# OpenWave build frontend

`./build-openwave` is the front door to the GN and Ninja build. GN still generates the graph and Ninja still decides which actions run. The frontend adds source discovery, repository awareness, a regeneration decision, a Soong-style terminal display and persistent logs.

```
./build-openwave [options] [targets...]
```

| Option | Effect |
| --- | --- |
| `-C DIR`, `--build-dir DIR` | GN output directory. Default `out/openwave-x86_64`, or `$OPENWAVE_BUILD_DIR`. |
| `-jN`, `-kN` | Passed to Ninja. |
| `-n`, `--dry-run` | Passed to Ninja as `-n`. |
| `--verbose` | Show full commands instead of descriptions. |
| `--quiet` | Print only problems and the final line. |
| `--no-color` | No colour sequences (`NO_COLOR` is honoured too). |
| `--no-interactive` | Line-by-line output even on a terminal. Also chosen automatically when stdout is not a terminal, `TERM` is `dumb` or `CI` is set. |
| `--rescan` | Ignore the scan cache and rescan everything. |
| `--force-gn` | Always run `gn gen`. |
| `--scan-only` | Run discovery and stop. |
| `--gn PATH`, `--ninja PATH` | Tool locations (also `$OPENWAVE_GN`, `$OPENWAVE_NINJA`). |

Targets are Ninja targets (`gn ls` labels as Ninja sees them). Ctrl-C and SIGTERM stop Ninja and restore the terminal. The exit status is Ninja's, 1 for scan or GN failures, and 130 for an interrupt.

## What each run does

1. **Scan.** `Scanning source directories...` then `Checking repository state...`. See below.
2. **Decide.** `Checking build configuration...` compares the scan with the record of the last successful `gn gen` for this build directory (`out/discovery/discovery_state.json`).
3. **Generate, only when needed.** `Updating module registry...` (only if the registry changed) and `Generating Ninja build files...`, or `Build graph unchanged.`
4. **Build.** Ninja runs with `--frontend_file` pointing at a FIFO and the frontend renders the stream.

| Change | What happens |
| --- | --- |
| C/C++ source or header edited | No GN. Ninja rebuilds the affected actions only. |
| `BUILD.gn`, `.gni`, `.gn` edited | `gn gen`. |
| Build arguments (`args.gn`) edited | `gn gen`. |
| New or removed `openwave_module` | Registry rewritten, then `gn gen`. |
| New source file | Reported. Warns when the module's `BUILD.gn` does not list it. Never added to a target automatically. |
| Removed source file | Error before building when the module's `BUILD.gn` still lists it. |
| Branch or revision change in a repository that owns build files | `gn gen`. |
| Repository manifest (`.repo/manifest.xml`, `.repo/manifests/*.xml`) change | `gn gen`. |
| Nothing changed | Plain incremental Ninja. |

## Modules

A `BUILD.gn` is a buildable module only if it declares one with the template from `//build/templates/module.gni`:

```
openwave_module("example") {
  deps = [ ":example_daemon" ]
}
```

`openwave_module` is a `group`. The scanner finds the declaration by text and writes `out/discovery/module_registry.gni`:

```
openwave_discovered_modules = [
  "//system/services/example:example",
]
```

`//build/modules:modules` depends on that list, so discovered modules are part of GN's real graph. The group is not part of `//:default`. Build it with `./build-openwave //build/modules:modules` (as the Ninja target `build/modules:modules`). Helper, fixture and third-party `BUILD.gn` files without the declaration are never registered. Two declarations of the same label are an error.

What is scanned is configured in `build/frontend/discovery.json`: ignored names and root-relative paths (`out`, `toolchain`, `rootfs`, `third_party`, `build/gn`, `docs` and others), `repo_only` directories (large upstream repositories where only the revision is tracked), extra watched files and the source extensions that get "undeclared file" checks.

## Discovery files

All under `out/discovery/`. Files with content that did not change are not rewritten.

| File | Content |
| --- | --- |
| `module_registry.gni` | The sorted module list above. |
| `source_inventory.json` | `schema`, `build_files` (path to sha256), `manifests`, `modules` (label to name, path, file), `repositories` (file count and digest of the sorted file list). |
| `repository_inventory.json` | `schema`, `repo_tool` (a `.repo` directory exists above the tree), `repositories` (path to `kind` of `git`, `submodule`, `worktree`, `gitfile` or `invalid`; `head`; `branch`; `dirty_digest`; `scanned`). |
| `discovery_state.json` | Per build directory: digests recorded after the last successful `gn gen`. |
| `scan_cache.json`, `source_files.json.gz` | Internal. Directory mtimes and build-file hashes, and the previous file lists used to report added and removed files. |

A corrupt or wrong-schema cache is reported as a warning and rebuilt. `--rescan` ignores it.

Git is used for speed and revision data (`git ls-files -z --cached --others --exclude-standard`, `git status --porcelain=v2 -z`, `git rev-parse`) and never changes a repository. The filesystem and content hashes decide what changed: an uncommitted edit builds immediately, and the commit hash alone is never trusted. Directories are tracked by mtime so unchanged ones are not listed again. Only build files (`BUILD.gn`, `.gni`, `.gn`, watched files) are hashed, and only when size or mtime changed.

## Terminal

On a terminal the display follows Soong's `smart_status`: a scrolling region with the action table below it.

```
[ 33% 1/3] target C++: appd
[ 0:12 ] target C++: appd
[ 0:16 ] target Qt: Ocean Browser
```

The first line is the last completed action with percent (rounded down) and counts. Each other line is a running action with its own timer, redrawn every second and whenever an action starts or finishes. The table is a quarter of the terminal height, between 1 and 10 rows. Lines older than 30 s turn yellow and older than 60 s red unless colour is off. The display follows `SIGWINCH`, clears itself before any diagnostic and restores margins and cursor on success, failure and interrupt. Without a terminal each finished action is one plain line.

## Action descriptions

Descriptions come from GN. Compile and link rules in `build/toolchain/clang_toolchain.gni` use `$side C: {{label_name}}`, `C++`, `Asm`, `StaticLib`, `SharedLib`, `Link`, with `side` set to `host` or `target` by the toolchain. Copies read `Install: <output>`. Actions set `mnemonic` in their templates, for example `target RPM: appd` or `target CMake: zlib`.

GN does not allow whitespace in a mnemonic and prints `<mnemonic> <label>`. OpenWave mnemonics therefore use `~` for spaces, and the frontend turns `~` into a space and drops the trailing label when the description has exactly that shape. Templates accept `description_kind` and `display_name` to override the middle and the name.

## Ninja frontend protocol

Stock Ninja has no `--frontend_file`. `patches/ninja/0001-frontend-file.patch` adds it to upstream Ninja 1.13.2 as a new `Status` implementation (`src/status_serializer.{h,cc}`). It writes the length-delimited `ninja.Status` messages of AOSP's `frontend.proto` (`TotalEdges`, `BuildStarted`, `BuildFinished`, `EdgeStarted`, `EdgeFinished`, `Message`) without any protobuf library. Fields Ninja cannot supply (user and system time, memory, changed inputs, estimates) are left unset.

Build it with:

```
python3 build/frontend/ninja_build.py --fetch
```

That downloads the pinned source tarball (sha256 checked), applies the patch and installs `out/frontend/bin/ninja`. Without `--fetch` it never touches the network. If no Ninja with the option is found, the frontend runs stock Ninja and says so.

The reader (`ninja_reader.py`) drains the FIFO on its own thread into a bounded queue. A failing or slow renderer or logger cannot block Ninja: events are dropped and counted instead, and a failing output is disabled and reported. Malformed messages are skipped, truncated streams are reported, and a Ninja that never connects is detected when it exits.

## Logs

Under `out/`, the previous run's file is kept with an `.old` suffix.

| File | Content |
| --- | --- |
| `build.log` | Human-readable: every phase message, finished action with duration and status, scan changes, GN regeneration reasons. |
| `error.log` | Failed actions with command and output, warnings from successful actions, Ninja warnings and errors. |
| `verbose.log.gz` | Everything: GN and Ninja command lines, action start and finish records with full commands and captured output. |
| `build.trace.gz` | Chrome trace JSON (`traceEvents`, one complete event per action). |
| `build_progress.pb` | The raw frontend stream, every frame as a varint length followed by a `ninja.Status` message. |
| `build_metrics.json` | `schema`, `scan_seconds`, `gn_seconds`, `ninja_seconds`, `total_seconds`, `exit_status`, `build_dir`, action counts, `frames`, `slowest_actions`, `failed_actions`, `dropped_log_lines`. |

Commands and output are redacted for tokens, passwords, secrets, API keys, authorization headers and URL credentials. Environment variables are never written.

## Tests

```
python3 -m unittest discover -s build/frontend/tests -t .
```

The unit tests need nothing else. The integration tests (`test_frontend.py`) run the real `gn` and the patched Ninja against a generated toy project and are skipped when either is missing. They cover clean, incremental and no-change builds, source, header, `BUILD.gn` and `.gni` edits, new, removed and renamed modules, uncommitted and untracked files, a tree without Git, parallel builds, failing and invalid builds, SIGINT and SIGTERM, corrupted caches and non-interactive output. Scanner tests also cover nested repositories, worktrees, submodules and `repo` manifests.

## Not covered

- The `repo` tool itself is not run. Manifests are detected and hashed.
- GN has no glob. Source lists stay explicit in `BUILD.gn`.
- Rust and kernel actions have no descriptions yet because the tree has no such rules.
- Windows is not supported.
