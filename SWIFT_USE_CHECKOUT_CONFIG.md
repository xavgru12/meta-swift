# Plan: SWIFT_USE_CHECKOUT_CONFIG in wrynose

Port the existing `SWIFT_USE_CHECKOUT_CONFIG` behaviour from the `bootstrap`
branch into `wrynose`'s `swift-native.bb`. No redesign — same flag, same
task, same semantics.

## Changes to `recipes-devtools/swift/swift-native.bb`

1. **Flag**

   ```bitbake
   SWIFT_USE_CHECKOUT_CONFIG ?= "0"
   ```

2. **Config file**

   ```bitbake
   SRC_URI += "${@bb.utils.contains('SWIFT_USE_CHECKOUT_CONFIG', '1', 'file://checkout-config.json', '', d)}"
   ```

3. **PV switch** (anonymous python, same sstate isolation as the bootstrap
   branch)

   ```bitbake
   python __anonymous() {
       use_checkout_config = d.getVar("SWIFT_USE_CHECKOUT_CONFIG") == "1"
       swift_version = d.getVar("SWIFT_VERSION")

       if use_checkout_config:
           d.setVar("PV", "repro")
       else:
           d.setVar("PV", swift_version)
   }
   ```

4. **Checkout task** — identical to the bootstrap branch's
   `do_swift_checkout`

   ```bitbake
   do_swift_checkout[network] = "1"
   do_swift_checkout() {
       cd ${S}
       git fetch

       if [ "${SWIFT_USE_CHECKOUT_CONFIG}" = "1" ]; then
           CHECKOUT_CONFIG="${WORKDIR}/checkout-config.json"
           ./utils/update-checkout --clone --scheme repro --config "${CHECKOUT_CONFIG}" || true
       else
           ./utils/update-checkout --clone --scheme "release/${SWIFT_VERSION}"
       fi
   }

   addtask swift_checkout after do_unpack before do_patch
   ```

5. **Config file placement** — not committed to the layer. Supplied the same
   way the bootstrap branch does it: a local `checkout-config.json` on the
   search path (`files/`), present only on the machine that sets
   `SWIFT_USE_CHECKOUT_CONFIG = "1"`.

## Validation

- `SWIFT_USE_CHECKOUT_CONFIG = "0"` (default): unchanged behaviour, offline
  builds (`BB_NO_NETWORK`) keep working.
- `SWIFT_USE_CHECKOUT_CONFIG = "1"` with the config provided: builds with
  `PV = "repro"`, sstate isolated from tag builds.
- Full `bitbake core-image-minimal` green in both configurations.
