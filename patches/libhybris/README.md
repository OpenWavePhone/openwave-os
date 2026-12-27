# OpenWave libhybris patches

For the libhybris commit pinned in `scripts/sources.json`. `//build/third_party/libhybris` applies them to a copy.

- `0001-build-link-libcxx.patch` links libc++ and libc++abi instead of libstdc++ and libsupc++.
- `0002-wayland-initialize-dequeue-fence.patch` gives a window buffer no fence until it has one, so that a stray file
  descriptor is not waited on.
- `0003-build-with-clang-and-libcxx.patch` adds includes that GCC's library provided by accident, corrects three trace
  messages that passed C++ objects to a `printf`-style function, finds the generated Wayland headers when the build
  directory is separate, and leaves out the test programs.
