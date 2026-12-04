# Tasks

## Task 1: update-checkout `--clone --tag` with existing checkouts

**Problem:** `update-checkout --clone --tag X` leaves repositories on their
current branch without checking out tag X when the repositories already exist
(silent failure). A fresh clone works, and `--tag X` without `--clone` works.

**Fix:** local branch `update-checkout-clone-tag-fix` in `swift-project`
(`~/code/swift-project/swift`, commit `f96c5c69c0d`): after cloning,
`obtain_additional_swift_sources` checks for the requested tag locally and
checks it out instead of the scheme branch, so a single `--clone --tag X`
invocation lands every fresh clone on tag X.

## Task 2: replace wrynose's hardcoded presets with upstream `bootstrap_stage0`/`bootstrap_stage2`

Delete the two self-contained preset files. Use the upstream presets from
`swift/utils/build-presets.ini`, keeping the wrynose flags **in the preset
vars file**: the delta ini is only a minimal placeholder skeleton, all flag
values live in the vars file.

### Preset-mode mechanics (verified against swift-6.4.3-RELEASE `build-script`)

- `--preset-file` is `action=append`: multiple ini files are loaded together
  and mixins resolve across files. Passing any `--preset-file` disables the
  auto-loaded default (`build-presets.ini` + `~/.swift-build-presets`), so
  list the upstream file explicitly too.
- `--preset-vars-file` (append) loads `name=value` lines (split on the first
  `=`, value keeps everything after it) into preset substitutions.
  Substitutions are applied as `string % values` on preset option values and
  raw option names — i.e. they fill `%(name)s` placeholders. A literal key
  without a placeholder is not affected; the delta ini therefore declares the
  keys with `%(name)s` placeholder values and the vars file supplies the
  actual flag values.
- Whitelisted CLI flags alongside `--preset`: `-j/--jobs`, `--lit-jobs`,
  `--build-dir`, `--reconfigure`, `--distcc`, `--sccache`,
  `--cmake-c-launcher`, `--cmake-cxx-launcher`, `--swiftsyntax-install-prefix`,
  `--dry-run`, `--dump-config`, `--expand-invocation`.
- **Not** accepted in preset mode: `--extra-cmake-options`,
  `--extra-swift-args`, `--host-cc`/`--host-cxx` (argparse error). The
  `bootstrap` branch's `swift-source-native.bb` passes exactly those with
  `--preset` — a latent bug that only went unnoticed because `do_compile` was
  served from sstate.
- `--expand-invocation` prints the fully expanded build-script command
  without building — use it to verify the vars file took effect.

### Stage 0 (`yocto_stage0` → upstream `bootstrap_stage0`)

Delta ini (`yocto-stage0.preset.ini`) — keys only, values come from the vars
file:

```ini
[preset: yocto_stage0]
mixin-preset=bootstrap_stage0
llvm-targets-to-build=%(llvm_targets_to_build)s
llvm-cmake-options=%(llvm_cmake_options)s
llvm-install-components=%(llvm_install_components)s
relocate-xdg-cache-home-under-build-subdir
```

Vars file (`yocto-stage0.vars`) — all wrynose flag values:

```
host_cc=<clang-native path>
host_cxx=<clang++-native path>
build_subdir=yocto-stage0
install_destdir=<dest>
llvm_targets_to_build=X86;ARM;AArch64
llvm_cmake_options=-DCLANG_DEFAULT_LINKER=lld -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_USE_LINKER=lld -DLLVM_INCLUDE_BENCHMARKS=OFF
llvm_install_components=llvm-ar;llvm-nm;llvm-ranlib;clang;clang-resource-headers;builtins;runtimes;clang-features-file;llvm-symbolizer;lld
```

Upstream stage0 already provides: `release`, `libdispatch`,
`skip-early-swiftsyntax`, `skip-early-swift-driver`,
`build-runtime-with-host-compiler=0`,
`-DSWIFT_ENABLE_SWIFT_IN_SWIFT:BOOL=NO`, install flags.

### Native (`yocto_native` → upstream `bootstrap_stage2`)

Delta ini (`yocto-native.preset.ini`):

```ini
[preset: yocto_native]
mixin-preset=bootstrap_stage2
assertions
no-swift-stdlib-assertions
swift-enable-ast-verifier=0
swift-driver
build-ninja
build-swift-static-stdlib
build-swift-static-sdk-overlay
install-static-linux-config
install-swiftsyntax
install-swift-driver
swift-install-components=%(swift_install_components)s
llvm-install-components=%(llvm_install_components)s
llvm-targets-to-build=%(llvm_targets_to_build)s
extra-swift-cmake-options=%(extra_swift_cmake_options)s
llvm-cmake-options=%(llvm_cmake_options)s
relocate-xdg-cache-home-under-build-subdir
```

Vars file (`yocto-native.vars`):

```
build_subdir=yocto
install_destdir=<dest>
swift_install_components=autolink-driver;compiler;clang-resource-dir-symlink;libexec;stdlib;swift-remote-mirror;sdk-overlay;static-mirror-lib;toolchain-tools;license;sourcekit-inproc
llvm_install_components=llvm-ar;llvm-nm;llvm-ranlib;llvm-cov;llvm-profdata;llvm-objdump;llvm-objcopy;llvm-symbolizer;IndexStore;clang;clang-resource-headers;builtins;runtimes;clangd;libclang;lld;LTO;clang-features-file
llvm_targets_to_build=X86;ARM;AArch64
extra_swift_cmake_options=-DSWIFT_USE_LINKER=lld -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld
llvm_cmake_options=-DCROSS_TOOLCHAIN_FLAGS_LLVM_NATIVE='-DCMAKE_C_COMPILER=clang;-DCMAKE_CXX_COMPILER=clang++' -DCLANG_DEFAULT_LINKER=lld -DLLVM_USE_LINKER=lld -DLLVM_ENABLE_TERMINFO=OFF
```

Upstream stage2 already provides: `bootstrapping=hosttools`, foundation,
libdispatch, xctest, swift-testing, swift-testing-macros, llbuild, swiftpm,
install-*.

### Recipe changes

- `swift-stage0-native.bb`:

  ```
  ./utils/build-script \
      --preset-file=${S}/utils/build-presets.ini \
      --preset-file=${UNPACKDIR}/yocto-stage0.preset.ini \
      --preset=yocto_stage0 \
      --preset-vars-file=${UNPACKDIR}/yocto-stage0.vars
  ```

- `swift-native.bb`: same shape with `yocto-native.preset.ini` /
  `yocto-native.vars` / `--preset=yocto_native`.

- Delete `yocto-stage0.preset.ini` and `yocto-native.preset.ini` (the old
  full copies); add the two delta ini files and two vars files under
  `recipes-devtools/swift/files/`.

### Caveats

- Mixins append their options after the mixed-in preset; a key re-declared in
  the delta ini yields the delta value (later occurrence wins), but upstream
  keys that are not re-declared remain — stage0 still carries upstream's
  `extra-llvm-cmake-options=-DLLVM_TARGETS_TO_BUILD=AArch64;X86` alongside
  the delta `llvm-targets-to-build=X86;ARM;AArch64`. Check the expanded
  invocation (`--expand-invocation`) and, if the upstream `-D` wins at cmake
  time, override it in the delta ini (`extra-llvm-cmake-options=%(... )s` with
  the desired value in the vars file).
- Vars values must not contain a bare `%` (they are inserted via
  `%`-interpolation); multiline cmake options must be written as one line
  (build-script shell-splits the value).
- Validate: `swift-stage0-native` and `swift-native` build from clean, and
  `core-image-minimal` stays green with the target-side recipes
  (`swift-stdlib`, `libdispatch`, `swift-foundation*`, `swift-testing`,
  `swift-xctest`).
