# Swift native toolchain bootstrap

This document explains how `swift-source-native.bb` produces the native Swift
toolchain, why the Swift sources are compiled **twice**, and how this compares
to the restructured approach on upstream `origin/wrynose`.

## Why Swift is built twice

Swift is written in Swift, so building a compiler from source requires a
bootstrap cycle:

1. **Stage 0** – a *minimal* compiler built from C/C++ only (no prebuilt Swift
   anywhere). This is possible solely because of
   `-DSWIFT_ENABLE_SWIFT_IN_SWIFT:BOOL=NO`, which disables the
   swift-syntax-based macro plugins (the only parts of the compiler written in
   Swift). Stage 0 produces llvm, clang, swiftc, the stdlib and libdispatch.
   The stdlib and libdispatch are compiled by the clang that stage 0 itself
   just built (`build-runtime-with-host-compiler=0`).

2. **Stage 2** – the *shipped* toolchain, rebuilt from scratch using the
   stage 0 compiler as host compiler (`bootstrapping=hosttools`). In addition
   to the compiler it builds Foundation, libdispatch, XCTest, swift-testing
   and its macros, llbuild and SwiftPM, and installs all of them.

The two passes are therefore not the same build repeated: stage 0 is a
deliberately minimal bootstrap compiler, stage 2 is the full product build
compiled by that bootstrap. (This is also why the native sysroot contains
`usr/lib/swift/host/plugins/libTestingMacros.so` even though `swift-testing`
has its own recipe: the host-side module and macro plugin come from the stage
2 build, while `swift-testing.bb` only cross-compiles the *target* library.)

`swift-source-native.bb` uses the upstream presets `bootstrap_stage0` and
`bootstrap_stage2` from `swift/utils/build-presets.ini` verbatim (plus
`--extra-cmake-options`), and checks out the sources with
`utils/update-checkout --clone --scheme "release/${SWIFT_VERSION}"`.

### Recipe workarounds

- The recipe hunts for `ld.lld` inside `clang-native`'s workdir and symlinks
  it over `ld`/`ld.gold` in a PATH shim (`${B}/linker-shim`), and passes
  `-Xlinker -fuse-ld=lld` / `-DCMAKE_LINKER=ld.lld` to force lld everywhere.
- `SWIFT_USE_CHECKOUT_CONFIG=1` switches the checkout to a pinned
  `checkout-config.json` (the "repro" scheme, `PV=repro`); the default `0`
  uses the `release/${SWIFT_VERSION}` branch scheme instead. The current
  builds use `0`.

## Known compiler bug: swift-testing module interface

The stage 0 / stage 2 compiler checked out from the `release/6.3` branch tip
identifies as `6.3.2-dev`. That snapshot misprints the
`@exclusivity(unchecked)` attribute of a stored property as
`@_optimize(none)` when emitting a module interface under
`-enable-library-evolution`. swift-testing 6.3's
`Sources/Testing/CMakeLists.txt` hardcodes
`-enable-library-evolution -emit-module-interface`, so compiling
`swift-testing.bb` fails interface verification:

```
Testing.swiftinterface:413:2: error: '@_optimize(none)' attribute cannot be applied to stored properties
```

`0001-Fix-unsupported-stored-property-optimization-attribute.patch` works
around it by converting the global stored property
`failureBreakpointValue` (in
`Sources/Testing/Issues/Issue+Recording.swift`) into a computed property
backed by a private store. The attribute is kept on the backing store, which
never appears in the emitted interface. This patch is only needed for the
6.3-source + 6.3.2-dev-compiler combination.

## Comparison with upstream `origin/wrynose`

The `wrynose` branch restructures the same two-phase bootstrap into two
separate recipes and self-contained preset files:

- `swift-native.bb` (provides `virtual/swift-native`) – one
  `build-script --preset=yocto_native` run, compiled by
  `virtual/swift-bootstrap-native`.
- `virtual/swift-bootstrap-native` providers:
  - `swift-bootstrap-native` (default): the prebuilt swift.org **tarball**,
    zero compilation.
  - `swift-stage0-native`: source build with **no prebuilt Swift**
    (`yocto_stage0` preset), pinned to **6.3.3-RELEASE** because
    `swiftlang/swift` commit `e3641f68cc2` (2026-01-22) made a host Swift
    compiler mandatory from 6.4 on; 6.3.x is the last self-bootstrappable
    series.

Structurally both designs are the **same shape**: minimal C/C++-only stage 0,
then one full product build with `bootstrapping=hosttools`. The core
(LLVM/clang/swiftc/stdlib/libdispatch) is compiled twice in both. Neither does
the full upstream 3-stage validation cycle (stage1 -> stage2).

The differences:

| | `swift-source-native` (this branch) | `wrynose` |
|---|---|---|
| stage 0 version | `release/6.3` branch tip (**6.3.2-dev**) | pinned **6.3.3-RELEASE** (`swift-bootstrap-version.inc`) |
| shipped version | same 6.3.2-dev snapshot | **6.4.3-RELEASE** (`swift-version.inc`) |
| presets | upstream `bootstrap_stage0`/`bootstrap_stage2` + CLI flags | self-contained `yocto-stage0.preset.ini` / `yocto-native.preset.ini` |
| stage 0 assertions | on (`mixin_buildbot_linux` sets assertions) | off (plain `release`) |
| lld handling | `ld.lld` workdir hunt + linker-shim + `-fuse-ld=lld` | preset: `CLANG_DEFAULT_LINKER=lld`, `LLVM_USE_LINKER=lld`, lld installed |
| sources | `update-checkout` clone inside a task (network, no offline builds) | all ~30 repos in `SRC_URI` (offline, `SRCREV_FORMAT`, SPDX) |
| swift-testing | separate target recipe + 2 patches (dynamic library, interface bug) | separate target recipe, **no patches** (6.4.3 sources + 6.4.3 compiler) |

The practical consequence: because this branch builds a branch-tip dev
snapshot, it ships a compiler with the `@_optimize(none)` interface-printer
bug and therefore needs the swift-testing patch. Wrynose avoids the bug
entirely by pinning both the bootstrap and the shipped toolchain to release
tags.

## Takeaways

- The two compilations are inherent to bootstrapping Swift from source; the
  second build is the product build, not a redundant validation pass.
- Pinning the bootstrap compiler to a release tag (6.3.3) and shipping a
  release-tagged toolchain eliminates the dev-snapshot compiler bugs.
- Porting `wrynose`'s preset files and `SRC_URI`-based source enumeration
  would remove the `ld.lld` shims and enable offline builds.
