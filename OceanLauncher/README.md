# Ocean

The shell and the apps of OpenWave OS. Each folder except `OceanCalculator` is its own repository, added here as a Git submodule.

| Folder | App | Application ID |
| --- | --- | --- |
| `OceanLauncher` | The shell: home screen, app drawer, lock screen, Quick Menu and the Wayland compositor | `com.openwave.shell` |
| `OceanSettings` | Settings | `com.openwave.settings` |
| `OceanFiles` | Files | `com.openwave.files` |
| `OceanBrowser` | Ocean Browser, on WPE WebKit | `com.openwave.ocean` |
| `OceanPhotos` | Photos | `com.openwave.photos` |
| `OceanPhone` | Phone | `com.openwave.phone` |
| `OceanUnarchiver` | Opens archives | `com.openwave.unarchiver` |
| `OceanCalculator` | Calculator | `com.openwave.calculator` |
| `OceanNotes` | Notes | `com.openwave.notes` |

Build them from the root of the OpenWave OS tree, after configuring the build as described in the top-level `README.md`:

```sh
./build-openwave -C out/openwave userspace
```

This leaves out Ocean Browser, because its web engine has no GN recipe yet.

`./run-openwave` shows the phone in a window, with a screen of 544x960 pixels. The design size is 768x1366; use `--resolution 768x1366` for that. The width must be a multiple of eight.

How the shell chooses its display, and how it draws through Android's drivers, is described in [OceanLauncher/WAYLAND.md](OceanLauncher/WAYLAND.md).
