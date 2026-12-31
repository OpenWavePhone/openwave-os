# OpenWave phoc patches

`openwave-phoc-0.59.0.patch` is against the released phoc 0.59.0, which has wlroots 0.20.2 inside. `//build/third_party/phoc` applies it to a copy.

- Fixes from phoc's and wlroots' own repositories, as Debian's package `0.59.0-1` has them.
- Without the GNOME desktop library. phoc only used it to split a keyboard layout's name, such as `us+intl`.
- Without the label that shows a workspace's name, which needs Pango, and without the menu entry, which needs `msgfmt`.
- X11 headers only when phoc is built for X11 programs. OpenWave has no Xwayland.
- cairo is named as a dependency. It used to come with the GNOME desktop library.

`scale-to-fit.patch` adds `fit=WIDTHxHEIGHT` to the settings of a screen: phoc chooses the largest scale, in steps of 1/20, at which about that much fits. phoc's own choice goes by the pixel density, and doesn't give OceanShell the room it is designed for.
