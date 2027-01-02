# OpenWave phoc patches

`openwave-phoc-0.59.0.patch` is against the released phoc 0.59.0, which has wlroots 0.20.2 inside. `//build/third_party/phoc` applies it to a copy.

- Fixes from phoc's and wlroots' own repositories, as Debian's package `0.59.0-1` has them.
- Without the GNOME desktop library. phoc only used it to split a keyboard layout's name, such as `us+intl`.
- Without the label that shows a workspace's name, which needs Pango, and without the menu entry, which needs `msgfmt`.
- X11 headers only when phoc is built for X11 programs. OpenWave has no Xwayland.
- cairo is named as a dependency. It used to come with the GNOME desktop library.

`function-keys.patch` lets the shell claim F1 to F12. Ocean takes F6 to F8 for the side buttons on a computer's keyboard, and phoc would give those only to the window in use.

`held-button.patch` lets the window where a mouse button went down keep the pointer until the button is let go, the way a finger already works. Without it, a swipe from the edge of the screen went to the app as soon as the pointer left Ocean's narrow strip.

`mouse-turns-along.patch` does for a mouse that says where it points, such as the one of a VNC program, what `touch-any-screen.patch` does for fingers. Its clicks landed somewhere else while the phone was sideways. A resting mouse also stays at its place on the picture when the screen turns, and a click first looks at what is under it now.

`room-left.patch` keeps phoc running when bars and the keyboard ask for more room than the screen has. The room left for windows became negative, and wlroots stops the program when a window gets such a size.

`scale-to-fit.patch` adds `fit=WIDTHxHEIGHT` to the settings of a screen: phoc chooses the largest scale, in steps of 1/20, at which about that much fits. phoc's own choice goes by the pixel density, and doesn't give OceanShell the room it is designed for.

`touch-any-screen.patch` ties a touchscreen to the screen if there is only one. phoc does this for screens that are built in, which it tells by names such as `DSI-1`. On any other, touches wouldn't turn along with the picture.

`turn.patch` turns the picture when the screen is turned. phoc used to show the old layout lying in a corner, then each window as it got its new size. Now the last picture stays until the windows and bars have their new size, for a second at most, and then the old picture turns and fades into the new one. It needs GLES. With another renderer the new layout just replaces the old one. It comes last, because `scale-to-fit.patch` changes the same file.
