# WLED Staircase Side Wipe Usermod

Custom WLED usermod for a single continuous LED run along the **side** of a staircase (not per-tread
segments), with one digital presence sensor (PIR or mmWave with a digital OUT pin) at each end.

## Behaviour

- **Start sensor** (data-in / pixel 0 end) → wipe on from the data-in end to the far end
- **End sensor** → wipe on from the far end to the data-in end
- Hold fully on, then **fade out** or **wipe off**, then the strip is switched off
- Both sensors are **locked out for the whole sequence** (wipe + hold + fade/wipe off)
- A sequence only starts while the strip is **off**. If you switch the lights on yourself (UI, preset,
  button, Home Assistant) the sensors are ignored until you switch them off again.
- Switching the strip off during a sequence cancels it.
- **Uses whatever WLED is showing**: the usermod never changes the segment's effect, colours, palette,
  speed or options. It only masks WLED's rendered frame (`handleOverlayDraw()`), so a static colour,
  any effect or a preset all wipe on and fade out as they are. Optionally a fixed colour can be used instead.
- On/off toggle on the **Info page** (same mechanism as audioreactive; not persisted - after a reboot the
  setting from the Usermods page applies). Disabling during a sequence stops it and switches the strip off.

## Settings (Config → Usermods → StaircaseSideWipe)

| Key | Default | Meaning |
| --- | --- | --- |
| enabled | on | master enable |
| pinStart / pinEnd | 25 / 32 | sensor GPIOs (Dig-Next-2 QEXP green / blue), shown as GPIO dropdowns |
| activeLow | off | sensor output is LOW when presence is detected |
| pull | on | internal pull-down (pull-up when active low) so an unplugged sensor reads "no presence" |
| debounceMs | 50 | sensor level must be stable this long |
| wipeMs | 2500 | wipe-on duration |
| holdMs | 20000 | fully-on hold (max 1 h) |
| fadeOutMs | 4000 | fade-out / wipe-off duration |
| smoothFadeOn | on | soft wipe edge instead of a hard one-pixel step |
| reverseWipeOff | off | wipe off instead of fading out |
| offFollows | on | wipe off runs in the walking direction (off = retracts back toward the triggering sensor) |
| instantOn | off | skip the wipe on |
| useCurrentColor | on | keep the segment's colour/effect; off = paint `color` |
| color | 16777215 | fixed colour (decimal 0xRRGGBB, or 0xWWRRGGBB for RGBW) |
| segment | -1 | -1 = whole strip, otherwise only the LEDs of that segment |
| powerOnDelayMs | 0 (1500 in the Dig-Next-2 build) | stay dark this long after switching the strip on from "off", so relays / the PSU (and Power Manager's anti-flash blackout) are done before the wipe starts |
| offAtBoot | on | switch the LEDs off once after boot so the sensors are armed |

v1 stored the pins as `startPin`/`endPin`; they are read as a fallback and saved as `pinStart`/`pinEnd`.

## JSON API

- `{"StaircaseSideWipe":{"enabled":false}}` - toggle (what the Info page button sends)
- `{"StaircaseSideWipe":{"trigger":"start"}}` / `"end"` - simulate a sensor (handy for testing)
- state: `"StaircaseSideWipe":{"on":true,"phase":0,"start":false,"end":false}`
  (phase 0 idle, 1 powering up, 2 wiping, 3 holding, 4 switching off)

## Hardware notes (QuinLED Dig-Next-2)

- Free GPIOs on the QEXP cable: 0, 25, 32, 33 (avoid GPIO0, it is a boot strapping pin). All 3.3 V logic.
- The three DC outputs are switched by Power Manager (`wled-usermod-powermanager`). With the stock
  QuinLED configuration they follow WLED on/off, so the outputs are powered while a sequence runs.
- With only USB-C power and the strip off, the red "broken fuse" LEDs can glow or pulse; with the strip on
  they are lit. This is documented by QuinLED and does not happen with the main PSU connected.

## Building (Dig-Next-2)

Use `dig-next-2-platformio-snippet.ini` as `platformio_override.ini` in a WLED **16.0.1** tree
(`git checkout v16.0.1`), with this repo and `wled-usermod-powermanager` cloned next to the WLED folder,
or replace the `symlink://` lines with the git URLs. Then `pio run -e dig-next-2`.

## License

EUPL-1.2 (compatible with WLED).
