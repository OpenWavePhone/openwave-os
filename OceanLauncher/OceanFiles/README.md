# Ocean Files selection actions

Hold a file or folder to enter selection mode and select that item. Row icons,
names and sizes slide right as selection circles fade in. Tap other rows to
toggle their selection; holding an already selected item keeps it selected.

- File operations live in the translucent bottom bar. The dropdown contains
  Sort and Show hidden folders.
- **Rename** appears in the bottom bar for exactly one selected item.
- **Delete** opens the shared frosted prompt. Deletion is permanent, includes
  folder contents, and starts only after choosing Delete in the confirmation.
- **Move** or **Copy** captures the selected items and exits selection mode.
  Browse to the destination, then choose **Move here** or **Copy here** in
  the bottom bar. The pending operation is kept while changing locations
  through the Locations page, which offers only **Cancel**. **Cancel** discards
  the pending operation.

New Folder and New File are available outside selection mode. Selection enables
Delete, Move, Copy and Cancel. Deselecting every item keeps selection mode active
with only Cancel available. Cancel restores the row positions and creation
actions. Unavailable actions fade to a blurred appearance and cannot be clicked.
During destination browsing, New Folder remains available so a destination can
be created. Reduced motion skips the row and action-state animations.

Opening a location or folder carries its name up into the top bar, where it
stands as the title until Search is tapped, and the new rows arrive one after
another along their lines. Going back sends the name down to the row it came
from. Rows that are removed, added or re-sorted move in place, the bottom bar
slides in and out, sheets and messages open and close, and the row or action
under a finger is lit. Reduce Motion in Accessibility settings turns all of
this off apart from the light under a finger.

Files preserves existing destination items and rejects placing a folder inside
itself. The source directory and item identities are checked before acting.
Transfers remain available while browsing and are not persisted on app exit.
Completed items are retained if a later item fails; the pending transfer then
contains only the remaining items.

Recursive operations include hidden contents and use directory handles without
following symbolic links. Copy preserves links as links. Delete removes links
inside a selected folder without deleting their targets. Mounted subtrees are
not traversed. File content and ordinary permission bits are preserved on copy;
move uses an atomic rename that refuses an existing destination. Between two
mounts, such as the home folder and Android User Data, a rename is impossible:
Files copies the item (keeping its modification time), flushes the destination
and only then removes the original. A failed copy leaves the original in place
and removes what was partly written.

`openwave-trash.c` builds `/System/Services/openwave-trash`, which appd runs for
Gallery's **Move to Trash**. It writes the same Trash that Files shows and
restores from; Files itself does not run it. Its test is `tests/test_trash.py`.

Backend tests are in `tests/FilesBackendTest.cpp`; dropdown, confirmation and
destination workflows are tested in `tests/tst_menu.qml`.
