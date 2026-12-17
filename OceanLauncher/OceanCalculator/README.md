# Calculator

The OpenWave calculator, application ID `com.openwave.calculator`.

It has the four operations with precedence, parentheses, percentages, sign change and an in-memory
history. `200+10%` is `220`, `200×10%` is `20` and `50%` alone is `0.5`. Results are shown to 12
significant digits. It requests no permissions.

It is installed into the system image as `/System/Applications/com.openwave.calculator` and builds
inside an [OpenWave OS](https://github.com/OpenWavePhone/openwave-os) tree.

The arithmetic has host tests that need only Qt Core and Qt Test:

    cmake -S OceanLauncher/OceanCalculator -B out/ocean-calculator-tests -G Ninja
    cmake --build out/ocean-calculator-tests
    ctest --test-dir out/ocean-calculator-tests --output-on-failure

LGPL-3.0, see `COPYING.LESSER`, `COPYING` and `NOTICE`.
