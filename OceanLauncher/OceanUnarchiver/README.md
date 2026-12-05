# Unarchiver

`com.openwave.unarchiver` extracts zip archives with libzip. It has no window:
everything it shows is a system prompt.

1. Opening it from the dock or drawer shows the file chooser. Opening a `.zip`
   from Files (Open with) skips the chooser.
2. Encrypted archives (AES or traditional PKWARE) ask for the password with the
   masked password prompt and ask again after a wrong password.
3. The Hairline progress prompt titled "Extracting" shows the bytes written.
   Hide closes the prompt; extraction continues.
4. A message reports how many files were extracted, or why it failed.

The archive is extracted into a new folder beside it, named after the archive.
When every entry sits in one top folder, that folder is used instead, so
`project.zip` holding `project/...` does not become `project/project/...`.
Existing folders are never reused: the next free `name (2)`, `name (3)`, ... is
created instead.

Entries are written only below the new folder. Absolute paths, `..`
components, control characters, symbolic links and special files are skipped
and counted in the final message. Directories are opened with `openat2`
`RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS`, and files are created with
`O_EXCL | O_NOFOLLOW`. Extraction stops before writing anything when the
archive is larger than the free space.

## Trust

Unarchiver is a trusted system component like Files and Settings: appd starts
it without the application sandbox, as the session user, in the SELinux domain
`openwave_unarchiver_t`. It needs this to create folders beside the archive,
which Landlock forbids for sandboxed applications. The exact installed ID and
executable pair is required (`userspace/daemons/appd/identity.c`).

`windowless = true` in `Application.toml` tells Ocean not to show a loading
screen. Only system bundles may declare it; appd and the manifest generator
refuse it for installed packages.

## Building and testing

libzip 1.12.1 is fetched by `./build-openwave userspace` into
`third_party/libzip-1.12.1` (SHA-256 checked) and linked statically with zlib,
liblzma, libzstd and OpenSSL from the OS. The extraction tests build libzip
archives, including AES-encrypted and hostile ones, and check the results:

```sh
cmake --build out/userspace-x86_64-unknown-openwave --target ocean-unarchive-test
S=toolchain/sysroot/x86_64-unknown-openwave
$S/lib64/ld-linux-x86-64.so.2 --inhibit-cache --library-path $S/lib64:$S/usr/lib64:$S/usr/lib \
    out/userspace-x86_64-unknown-openwave/OceanUnarchiver/ocean-unarchive-test
```

`scripts/test-openwave-boot.py --unarchiver` runs the guest suite
(`userspace/openrc/qa/unarchiver.start`) with Ocean's `UnarchiverHarness.h`
answering the prompts and the chooser.
