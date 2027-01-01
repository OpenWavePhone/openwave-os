# What GN builds, and what is still open

GN replaced an older build made of shell scripts and a hand-written `build.ninja`. Both are in Git history.

## Still open

1. **`rootfs/`.** `//:rootfs` starts from an existing `rootfs/` directory, which is not in Git. On x86_64 it supplies Python, NetworkManager, iwd, the browser engine, LXC, Waydroid and firmware. ARM64 builds Python, NetworkManager and iwd from source, and takes only fonts, settings and other data from it.
2. **The browser engine.** WPE WebKit has no GN recipe. `scripts/steps/browser-engine.sh` is the old script for it.
3. **Pinned sources.** GN uses the folders in `third_party/` as they are. `scripts/openwave-tool sync-sources --check` compares them with `scripts/sources.json`; the build does not.
4. **The host's `rpm`.** Images are made with the build computer's `rpm`, not with the one GN builds. Set `OPENWAVE_HOST_RPM` to choose it.
5. **Not tested on real hardware:** sound, Wi-Fi, Bluetooth and Ethernet.

## Scripts that still run outside GN

| Task | Command |
| --- | --- |
| Fetch the pinned sources | `scripts/openwave-tool sync-sources` |
| Check them | `scripts/openwave-tool sync-sources --check` |
| Kernel in `out/linux`, the default of `run-openwave` | `bash scripts/steps/kernel.sh` |
| Patch or build LLVM without GN | `bash scripts/steps/llvm-patch.sh`, `bash scripts/steps/llvm.sh` |
| Download the compiler without GN | `bash scripts/steps/prebuilt-sdk.sh` |
| Browser engine | `bash scripts/steps/browser-engine.sh [deps, media or engine]` |
| Qt adapter for WPE WebKit | `bash scripts/steps/wpe-qt-adapter.sh` |
| ModemManager | `bash scripts/steps/modem.sh` |

GN calls `scripts/openwave-tool`, a C++ program that is compiled when it is first needed (its source is in `scripts/tool`), and `scripts/steps/image-functions.sh`.
