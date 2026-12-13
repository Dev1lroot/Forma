# Contributing to Forma

Thanks for helping! A few ground rules keep the project healthy.

## Clean-room policy

Forma re-implements the *behaviour* and general look of SketchUp-style
modelling. It must never contain anything taken from proprietary products:

* no code, decompiled or otherwise derived from closed-source software;
* no icons, images, textures, fonts or UI artwork copied from them (all icons
  are original SVGs in `src/app/Icons.cpp`);
* no support for proprietary file formats that requires their SDKs or reverse
  engineering *in Forma*. Interchange goes through open formats (OBJ, glTF, STL).
  The one exception is the optional SketchUp plugin (`plugins/skp`): it only calls
  the public API of OpenSKP, a separately maintained third-party library (MIT)
  that its own authors made by reverse engineering. None of OpenSKP's code is in
  this repository (the build fetches it from its own), nothing in Forma's core
  depends on it, and patches to how `.skp` files are read or written belong in
  OpenSKP, not here. Don't add reverse-engineered code to Forma itself.

Public screenshots and documentation may be *looked at* for behaviour and
layout, but don't commit them to the repository.

## Building and testing

```sh
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
tools/headless-selftest.sh build   # scripted UI run on Xvfb, no window on your desktop
```

New geometry behaviour should come with a test in Animus' `tests/test_core.cpp` (the kernel is Animus now: see
below); Forma's `./build.sh test` runs Animus' tests with its own.

## Code style

* C++20, 4-space indentation, ~120 columns, `camelCase` methods, `trailing_` members.
* The geometry kernel and the physics are Animus (`../Animus`, github.com/Dev1lroot/Animus): the engine Forma shares
  with Spatia, built from beside Forma (or fetched). It has no Qt dependency. Keep it that way. It is in
  `namespace animus`; `forma::` reaches it too, so a forward declaration of one of its types goes in
  `namespace animus` (with `core/Animus.h` included).
* Every source file starts with `// SPDX-License-Identifier: AGPL-3.0-or-later`.

## License

By contributing you agree that your contributions are licensed under the
GNU Affero General Public License v3.0 or later.
