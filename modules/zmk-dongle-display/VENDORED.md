# Vendored copy: zmk-dongle-display

This folder is a copy of https://github.com/englmaxi/zmk-dongle-display at tag **v0.3.0** (MIT license, see `LICENSE` in this folder), with local changes for the Aurora Sofle dongle.

It is vendored here so the repository builds on its own, without fetching the add-on from anywhere else. `boards/shields/dongle_display` is a symlink to `modules/zmk-dongle-display/boards/shields/dongle_display`, so the shield is found through this repository's own `board_root` (see `zephyr/module.yml`). No extra module entry or `west.yml` change is needed.

## Local changes on top of v0.3.0

- `widgets/modifiers.c`: new `CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS` option. The modifier row shows the Mac symbols (control, option, command, shift) normally and switches to the Windows symbols (win, alt, control, shift) while the layer whose ID is `CONFIG_ZMK_DONGLE_DISPLAY_AUTO_MODIFIERS_WIN_LAYER` is active (3 = WIN here). The switch is keyed on the layer ID, so reordering layers in ZMK Studio does not change it.
- `usb_awake_blanking.c` (new): new `CONFIG_ZMK_DONGLE_DISPLAY_USB_AWAKE_BLANKING` option. While USB power is present the screen stays on and keeps updating; on battery it blanks after the idle timeout. Used together with `CONFIG_ZMK_DISPLAY_BLANK_ON_IDLE=n`.
- `custom_status_screen.c` and `CMakeLists.txt`: hook in and build `usb_awake_blanking.c` when that option is enabled.
- `Kconfig.defconfig`: declares the new options.

The settings that turn these on are in `boards/shields/splitkb_aurora_sofle_dongle/splitkb_aurora_sofle_dongle.conf`, so the keyboard halves are not affected.
