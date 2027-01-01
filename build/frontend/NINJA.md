# AOSP Ninja in the OpenWave build

`build-openwave` runs Google's Ninja and draws the build from its Protobuf event stream. GN still generates the build files. Soong is not used.

## The pinned Ninja

| | |
| --- | --- |
| Source | https://android.googlesource.com/platform/external/ninja |
| Commit | `75a0997a4be6439f824ef84834dbc9ab76ab34e5` (2025-02-11). The repository has no release tags. |
| `ninja --version` | `1.9.0.git` |
| Pin | `build/prebuilts/manifest.json`, `sources.ninja` |
| Patches | `patches/ninja-aosp/` |
| Binary | `out/frontend/aosp-ninja/bin/ninja` |

Build it once:

```sh
build/frontend/build-ninja.sh --fetch
```

`--fetch` is required before anything is downloaded. It is a shallow fetch of the pinned commit. Later runs rebuild only when the commit or a patch changes. `--force` rebuilds regardless.

Host requirements: a compiler with C++17 (`/usr/bin/c++`, or another one in `$OPENWAVE_HOST_CXX`), the libstdc++ and libc development files, `git` and `python3`, which Ninja's own `configure.py` needs. The binary links dynamically against libstdc++ and glibc. Ninja is stopped if `build-openwave` is killed.

There is no fallback to another Ninja. Without the pinned binary `build-openwave` stops and prints the command above. `--ninja PATH` or `$OPENWAVE_NINJA` selects a different binary, which must support `--frontend_file`.

### Patches

- `0001-configure-without-pipes.patch`: `configure.py` imports `pipes`, which Python 3.13 removed.
- `0002-frontend-file-leaves-signals-unblocked.patch`: the frontend serializer always created a `SubprocessSet`, which blocks SIGINT, SIGTERM and SIGHUP. With `--frontend_file` that left the build unable to react to Ctrl+C until a child printed or exited. The set is now created only for `--frontend`.

## The protocol

Read from `src/status.cc`, `src/status.h`, `src/frontend.proto` and `src/ninja.cc` at the pinned commit, and from `build/soong/ui/build/ninja.go` and `ui/status/ninja.go` in Android 14.

- `--frontend_file FILE` writes the stream to `FILE`. `--frontend COMMAND` runs `COMMAND` and gives it the stream on file descriptor 3. Only one of the two may be given.
- Each message is a varint32 byte length followed by one serialized `ninja.Status` (proto2).

| `Status` field | Number | Main contents |
| --- | --- | --- |
| `total_edges` | 1 | number of edges to run |
| `build_started` | 2 | parallelism, verbose, time estimates |
| `build_finished` | 3 | nothing |
| `edge_started` | 4 | id, start time, inputs, outputs, description, command, console, changed inputs |
| `edge_finished` | 5 | id, end time, exit status (sint32), output, CPU time, memory and I/O counters, tags |
| `message` | 6 | level and text of Ninja's own messages |

Soong creates a FIFO and passes `--frontend_file`. `build-openwave` does the same: a FIFO named `out/.ninja_fifo.<pid>`, read and decoded by `build/frontend/progress.cpp`, which needs no protobuf library. Neither side parses Ninja's human-readable output to follow the build.

The command is:

```
ninja [-jN] [-kN] [-n] --frontend_file <fifo> [targets...]
```

## Status lines

The label of a step is its Ninja description, set in the GN templates: `C`, `C++`, `ASM`, `StaticLib`, `SharedLib`, `Executable`, `Generate`, `Install`, `Package`, `Kernel`, `Image`, `Rootfs` and the external build systems (`CMake`, `Meson`, `Make`, `Autotools`, `Qt`), each after `host` or `target`. The regeneration step is shown as `GN:`. No step is labelled `Strip`, because the graph has no strip actions.

## Behaviour

- Exit status is Ninja's. Ctrl+C gives 130; SIGTERM and SIGHUP give 128 plus the signal number.
- A truncated or malformed stream is reported as a warning and does not replace Ninja's exit status.
- A second `build-openwave` on the same build directory is refused. Different build directories can build at once; if the log files are taken, the second writes its logs to `out/logs-<hash>/`.
- Without a terminal, and in CI, output is plain lines with no escape sequences.

## Build logs from a newer Ninja

This Ninja writes `.ninja_log` version 5 with its own command hash. Upstream Ninja 1.13 writes version 7.

- A directory last built with upstream Ninja would be **rebuilt completely**. `build-openwave` refuses it unless `--accept-full-rebuild` is given, and keeps the old log as `.ninja_log.v7`.
- In a directory built with this Ninja, running upstream `ninja` directly discards the log as too old, with the same result. Use `build-openwave`.

## Limitations

- **There is no cross-build recipe.** Ninja builds on x86_64 and on AArch64 (tried on 2027-01-01), each time for the computer itself.
- **These labels need the patched GN.** The templates put spaces in `mnemonic`, which stock GN rejects. The change that allows them is commit `7c252037` in `build/gn`. Update the submodule pointer together with the templates, or a fresh checkout cannot generate a build directory. `build/bootstrap-gn.sh` compares only commit IDs, so delete `out/gn/gn.revision` to rebuild after changing GN without committing.
- **Inner builds use the system `ninja`.** CMake and Meson packages (`scripts/openwave-tool external-build`) and the GN bootstrap are unchanged.
- **AOSP Ninja is older than upstream 1.13.** It is based on 1.9, with Google's changes. The current GN graph loads in both and lists the same commands. A full OS build has not been run with it.

## Tests

```sh
scripts/openwave-tool check ninja "build "
```

They build small GN projects, and need `gn` and the pinned Ninja. See the tests in `README.md`.
