# WLED Staircase Side Wipe Usermod

Custom usermod for continuous diagonal side-run LED strips on staircases.

Designed for a single continuous strip running along one side of the stairs (not traditional per-tread segments).

## Features

- Two digital sensors labeled **Start** (data-start / pixel 0 end) and **End** (opposite end)
- Trigger on Start sensor → wipe from start toward end
- Trigger on End sensor → wipe from end toward start
- Configurable lockout: ignores both sensors for the duration of wipe + hold so walking the stairs does not reverse the effect
- Fully configurable in the Usermods settings page:
  - Enable / Disable entire usermod (so you can take manual control)
  - Sensor GPIO pins (defaults: Start=25, End=32 — QEXP port on Dig-Next-2)
  - Wipe duration (ms)
  - Hold duration (ms)
  - Fade-out duration (ms)
  - Smooth fade-on each pixel (vs hard step)
  - Reverse wipe off (vs simple fade to black)
  - Instant on (skip wipe entirely)
  - Use current segment color **or** a configured color
- After the sequence finishes the lights go off and stay off until the next trigger

## Hardware Notes (Dig-Next-2)

- Free GPIOs on the included QEXP cable: GPIO 0, 25, 32, 33
- Recommended defaults: Start sensor on GPIO 25, End sensor on GPIO 32
- Sensors should be digital output (active-high like a PIR). mmWave modules with digital out work fine
- All GPIOs are 3.3V logic

## Building Firmware for Dig-Next-2

1. Clone the official WLED repository and the QuinLED firmware environment (or use the pre-configured `platformio_override.ini` from https://github.com/intermittech/QuinLED-Firmware).
2. In your `platformio_override.ini`, add or modify an environment based on the Dig-Next-2 section. See the included `dig-next-2-platformio-snippet.ini`.
3. Reference this usermod with:
   ```
   custom_usermods =
     audioreactive
     sht
     https://github.com/wayneblaylock/wled-staircase-side-wipe.git
   ```
4. Build and flash with PlatformIO.

You can also download a pre-built Dig-Next-2 binary from the QuinLED installer and then OTA a custom build later if preferred.

## First-Time Setup

1. Flash the firmware containing this usermod.
2. Connect to the controller and open the WLED UI.
3. Go to Config → Usermods.
4. Find the **StaircaseSideWipe** section.
5. Set your sensor pins, timings, and color preferences.
6. Save.
7. Wire the sensors to the chosen GPIOs (and GND). Most digital mmWave / PIR modules are active-high.

## Usage Tips

- Disable the usermod in settings whenever you want full manual control of effects, colors, or playlists.
- The “Use current segment color” option lets you change the color in the main UI; the next trigger will pick it up.
- Adjust wipe and hold times to taste. Shorter wipe = snappier, longer = more dramatic.
- Smooth fade-on looks better on denser strips.
- Test the sensors by watching the state or temporarily reducing hold time.

## License

EUPL-1.2 (compatible with WLED).

## Credits

Built for a specific staircase side-run install. Feel free to fork and improve.
