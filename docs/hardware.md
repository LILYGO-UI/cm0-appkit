# Hardware capability API

Independent applications can use `LilyGoUI::Hardware` after
`find_package(LilyGoUI CONFIG REQUIRED)`:

```cmake
target_link_libraries(my_app PRIVATE LilyGoUI::Hardware)
```

The target has no LVGL dependency. It is compiled into each application with
the AppKit source SDK and uses standard Linux interfaces at runtime:

```cpp
#include <cm0/hardware.h>

lilygo::ui::Hardware hardware;
lilygo::ui::HardwareCapabilities capabilities;
hardware.capabilities(&capabilities);

lilygo::ui::BatteryState battery;
if (hardware.read_battery(&battery) == lilygo::ui::HardwareError::ok &&
    battery.capacity_percent >= 0) {
    // Render the percentage supplied by the power_supply driver.
}
```

The first shared backends cover:

- backlight through `/sys/class/backlight/*/brightness` and
  `max_brightness`;
- battery presence, charge state and optional percentage through
  `/sys/class/power_supply/*`;
- volume and mute through native ALSA when its development library is
  available at build time, with an optional `amixer` adapter otherwise.

Native ALSA discovers playback controls across sound cards, preferring the
onboard ES8389/ES8311 codecs over HDMI or USB. It accepts standard playback
controls and split DACL/DACR controls, uses a perceptual dB volume scale and
limits the upper end to 0 dB. Setting volume to zero mutes controls that expose
a playback switch; raising the volume enables them again. Missing audio
devices or playback controls return `unavailable`, so the launcher disables
its volume slider. This backend has no LVGL dependency.

Applications must branch on `HardwareError`. `unsupported` means that the
platform has no matching backend, `unavailable` means that the standard
interface or device is not present, and `permission_denied` means that the
interface exists but the process is not allowed to use it. A battery read may
successfully return `capacity_percent == -1` when the BSP exposes a battery
device without fuel-gauge telemetry; this is the expected state for the
current K230 BSP.

The Debian T-Display-K230 image contains systemd, udev and NetworkManager.
Launcher builds with native ALSA do not require `alsa-utils` for volume
control, but still require a kernel sound device and usable playback controls.
The current BSP does not expose battery fuel-gauge telemetry.
Backlight writes require a target-side permission policy for the selected
sysfs node. The generated Debian image has not yet been boot-tested on the
board, so these runtime permissions and peripheral capabilities still require
device validation.

When native ALSA is found at configure time, AppKit sets
`LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS` to
`libasound2t64 | libasound2`; application package recipes that link
`LilyGoUI::Hardware` should append this variable to their runtime dependencies.

`HardwarePaths` lets a board profile select the Linux class roots and an ALSA
card/control, and lets host tests use synthetic sysfs trees. Native ALSA uses
automatic discovery for the default `default` card / `Master` control values;
explicit values restrict selection. Setting `amixer_program` to a custom
program or absolute path selects the command adapter, including test mocks.
The profile header `cm0/platform.h` also exposes the shared default roots for
`/sys`, `/dev`, IIO, I²C devices, and the modem path without requiring LVGL;
applications may use environment overrides for diagnostics while keeping the
profile defaults as their normal runtime paths.

Applications include `<cm0/platform.h>` and use `LILYGO_UI_DEFAULT_MODEM_PATH`
for the nRF9151 AT serial device. AppKit selects `/dev/ttyACM0` for CM0 and
`/dev/ttyS3` for K230 through `LILYGO_UI_PLATFORM`; applications do not need
their own board-specific serial paths. This supplies the device path only;
modem power and UART pin configuration are prepared by the device system.
K230's `/dev/ttyS1` connects to the nRF52840, so an AT response from that port
does not identify the nRF9151.

The first valid backlight is selected in name order, preferring a writable
device. `BacklightState::writable` lets applications disable controls when
the process cannot adjust the panel. The first battery entry is used. This is a profile
input, not an application-specific chip protocol. Sensor,
camera, serial/modem and network service adapters remain separate follow-up
backends; applications should not access raw I²C, GPIO or vendor registers
through this API.

## K230 nRF9151 bring-up

The [reference BSP UART3 patch](https://github.com/Xinyuan-LilyGO/T-Display-K230/blob/c27c58c07ca5e39d15f5dcf1b7103aead29282df/k230_bsp/overlay/buildroot-overlay/linux/0061-riscv-dts-rm69a10-enable-uart3-nrf9151.patch)
routes TX/RX to IO28/IO29 and returns IO50/IO51 to GPIO mode to avoid a UART3
RX conflict. It configures IO2 as a GPIO output but leaves the modem enable
level to userspace. A present `/dev/ttyS3` does not imply that the modem is
enabled or that the running DTB contains those pinctrl groups.

The [reference Launcher](https://github.com/Xinyuan-LilyGO/T-Display-K230/blob/c27c58c07ca5e39d15f5dcf1b7103aead29282df/k230_launcher/k230_phone_ui/src/ui_nrf9151_manager.c)
prepares the pinmux, holds `/dev/gpiochip0` line 2 high, and waits 600 ms before
opening the UART at 115200 8N1 without flow control. AppKit currently supplies
the modem path only; it does not perform that GPIO initialization. A system
component must provide the enable lifecycle when replacing the reference
Launcher. UART pin multiplexing belongs in the device tree.

For a manual enable test with libgpiod 2.x, first close other modem clients,
then run `gpioset -c gpiochip0 2=1` as root on the K230 and keep it running.
After at least 600 ms, use a separate serial client to send `AT` with CRLF to
`/dev/ttyS3`. The GPIO line must remain requested during the test; its value
is not guaranteed after `gpioset` exits. If the line is busy, inspect its
existing consumer with `gpioinfo -c gpiochip0 2` instead of replacing it.
See the [libgpiod gpioset documentation](https://libgpiod.readthedocs.io/en/v2.3.1/gpioset.html)
for command syntax and line lifetime. If enabling the module does not restore
responses, inspect the loaded DTB/pinctrl configuration for both
`uart3_nrf9151_pins` and `uart3_conflict_gpio_pins`.
