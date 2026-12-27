# Contributing

1. Open an issue that names the document or module.
2. Keep one module per file pair, with no dependency on the others where possible.
3. Add a test that fails without your change.
4. Run the checks:

```sh
cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure
python3 tools/check_profiles.py
```

**Never add** game files, BIOS files, save states, GS dumps or code extracted from a game.

For a profile change, state the disc version, the device, the scene and the numbers
before and after.
