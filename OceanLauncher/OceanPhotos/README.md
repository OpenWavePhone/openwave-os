# Gallery

The OpenWave photo gallery, **Gallery**, application ID `com.openwave.photos`.
The supplied `Photos.svg` is preserved as `assets/icon.svg`.

Gallery uses OpenWave's central Source Sans Pro fonts, thin white controls,
the theme's accent, translucent surfaces and a wallpaper-based background.

- **Timeline** with Days, Months and Years (segmented control or pinch); photos
  glide to their new places.
- **Albums** from folders, favourites and your own albums, shown as stacks that
  deal into a grid.
- **Your own albums**: **+** on the Albums page names a new album and lets you
  pick its photos (none is allowed). Inside it, **+** adds more, selected photos
  can be removed, and the menu renames or deletes it. Removing and deleting
  never touch the photo files.
- **Viewer** that grows out of the tapped tile, with swipe, parallax,
  pinch/double-tap zoom, a filmstrip and a details sheet (swipe up) showing
  capture date, size, camera and exposure from the photo.
- **Selection** (press and hold): favourite, add to album, move to Trash with Undo.
- **Moments** slideshow with slow drift, dissolves and progress lines.

## Your photos

Gallery declares `files.library`. When allowed, appd mounts the home folder and
Android User Data read-only into the Gallery sandbox, and Gallery shows the
photos in Pictures, Downloads, Documents and Android's DCIM, Pictures and
Download folders. Without it, only imported photos appear. Android photos
appear only if Android had started before Gallery was opened.

Gallery cannot change files itself. Move to Trash calls appd's `TrashFiles`;
OpenWave asks for confirmation and runs `/System/Services/openwave-trash` as the
user, which moves the photos into the home Trash (Files can restore them too).
Undo calls `RestoreTrashed`. See `userspace/daemons/appd/trash.c` and
`OceanLauncher/OceanFiles/openwave-trash.c`.

## Album database

Favourites and albums live in `albums.db` (SQLite, through Qt SQL) in Gallery's
private data; see `AlbumDb.cpp`. Photos are recorded by path, so a file moved or
renamed outside Gallery leaves its albums. On first use the earlier
`library.json` is imported and a copy is kept as
`library.json.before-albumdb`. After every change Gallery rewrites
`library.json` from the database for the system photo picker, so the portal
never opens a database that an application can write. If the database cannot be
opened, Gallery says so and leaves `library.json` alone.

On OpenWave, **Open image** and **Add photos** (shown without library access)
use the native File Chooser; imports are stored under the application's
persistent data using content hashes.

## Preview

From the repository root, using the exported host Qt development tools:

```sh
cmake -S OceanLauncher/OceanPhotos -B out/ocean-photos-concept/build -G Ninja \
  -DCMAKE_PREFIX_PATH="$PWD/toolchain" -DCMAKE_BUILD_TYPE=Release
cmake --build out/ocean-photos-concept/build --parallel 4
out/ocean-photos-concept/build/ocean-photos --concept --directory "$HOME/Pictures"
```

`--concept` adds a decorative status bar and home indicator for standalone
previews. The real compositor owns those elements on OpenWave. The default app
view leaves them out. The software scene renderer uses a tinted background and
rectangular thumbnails; the OpenWave GPU renderer enables blur and rounded masks.

```sh
out/ocean-photos-concept/build/ocean-photos --image /path/to/photo.png
out/ocean-photos-concept/build/ocean-photos --list-formats
QT_QPA_PLATFORM=offscreen out/ocean-photos-concept/build/ocean-photos \
  --concept --directory /path/to/photos --view albums --capture /tmp/gallery-albums.png
QT_QPA_PLATFORM=offscreen ctest --test-dir out/ocean-photos-concept/build --output-on-failure
```

`--view` accepts `photos`, `albums`, or `viewer`. A sample-library JSON array can
supply `path`, `album`, and ISO `date` fields using `--sample-library file.json`.
Concept captures in `out/ocean-photos-concept` reference existing local landscape
wallpapers; those images are not copied into this source directory or bundled.

## Image formats

Decoding uses `QImageReader` and Qt Quick's image loading system, including
orientation metadata and installed image-format plugins. The supported-format
menu and `--list-formats` query the actual runtime; no list of promised decoders
is hardcoded. GIF animations use `AnimatedImage` in the viewer.

The present SDK reports BMP, CUR, GIF, ICNS, ICO, JFIF, JPEG, JPG, PBM, PGM, PNG,
PPM, SVG, SVGZ, TGA, TIF, TIFF, WBMP, WEBP, XBM, and XPM. Some names are aliases.
HEIF/HEIC, AVIF, and camera RAW require additional decoder plugins; this concept
does not claim to decode them. More Qt image plugins can add formats without
changing the gallery interface.
