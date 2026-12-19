# Vision Gripper Hub v2.4 — final firmware

**How to flash (ESP32-S3 Glyph only - the camera is not touched):**
1. JP1 open, adapter on, Glyph USB-C plugged into this PC.
2. Double-click `FLASH_ESP32` (or `FLASH_ALL`, which now does the same). It flashes, then shows the Glyph's status, heat tracking and power report.
3. Double-click `CHECK_LINK` and switch the camera off and on when it asks: it says LINK_OK or which wire is dead.

The Glyph v1.6.2 works with the camera firmware already on it (v1.2.x, same link protocol v2).
The camera's own cooling (sensor sleep, slower clock) is in camera v1.3.1 in `2_camera`; it is only put on if you run
`2_camera\FLASH_CAMERA` yourself. Without it, `cam sleep` answers "camera refused"; everything else works.

| Board | Firmware | Folder |
|---|---|---|
| Glyph S3 Lucid (U1) | gripper v1.6.2: screen, camera auto-find, wire-cutter recognition, wire check, cooling + AI heat tracking, power saving | `1_glyph` |
| ESP32S-CAM + RHYX-M21-45 (U2) | camera v1.3.1: GC2145 or OV3660, measuring + recognition, wire check, sensor sleeps when idle | `2_camera` |

## Pins

**Glyph ↔ camera** (copper tracks on the v2.4 board)

| Glyph S3 Lucid | | ESP32S-CAM |
|---|---|---|
| D14 (GPIO14, TX) | → | IO13 (RX) |
| D13 (GPIO13, RX) | ← | IO14 (TX) |
| GND | — | GND |
| 5 V rail | — | 5V |

**On the Glyph:** servo signal D15 (GPIO15) → J2 S; LED ring D16 (GPIO16) → J4 DIN;
buttons SW4 GPIO39, SW5 GPIO38, SW6 GPIO40; screen SCK 35, MOSI 36, CS 21, DC 12, RST 42, BL 41.

**GMOD → camera (only to flash it, through J5):** TX → U0R (GPIO3), RX → U0T (GPIO1), G → GND.

## Easiest: one button
Double-click **FLASH_ALL.bat**. One window walks you through it and waits for Enter at each step:
1. Glyph: JP1 open, adapter on, Glyph USB-C in → flashes the Glyph.
2. Camera: adapter off, bridge JP2, adapter on, GMOD on J5 and plugged in → flashes the camera.
3. Remove JP2, switch the adapter off and on → it listens to the camera and asks the Glyph if it can see it.
Green OK lines = done. Everything is also saved in FLASH_ALL_log.txt.

The steps below do the same by hand.

## 1. Flash the Glyph
JP1 OPEN, adapter ON, Glyph USB-C into the PC → double-click `1_glyph/FLASH_GLYPH.bat`.
(Keeps saved settings: screen fit, servo calibration.)

## 2. Flash the camera (needs your hands)
If Windows shows the GMOD as "USB to UART Bridge Controller" with no COM port, run `2_camera/FIX_GMOD_DRIVER.bat`
once (click Yes): it installs the Silicon Labs CP210x driver from `esp\CP210x_driver`.
1. Adapter OFF, bridge JP2, adapter ON.
2. GMOD to J5, label to label; plug the GMOD into the PC.
3. Double-click `2_camera/FLASH_CAMERA.bat`.
4. Unplug the GMOD, adapter OFF, REMOVE JP2, adapter ON.

## 3. Run
JP1 bridged, JP2 open, adapter on, USB-C unplugged.

Screen: GRIPPER + CAM (green) / CAM ? (camera answers, sensor failed) / NO CAM (no answer), what it is doing, the last width, and the buttons.
If the camera TX/RX wires are crossed the other way, the Glyph swaps its pins by itself.
- **SW6 LEARN** — with the jaws EMPTY, remembers the background. Once after every power-on.
- **SW4 GRIP** — ring lights up, the camera looks: if it is the taught WIRE CUTTER the jaws close on it;
  anything else shows NOT WIRE CUTTER and the jaws stay open. (Nothing taught yet = grips anything.)
- **Hold SW4 for 1.5 s = TEACH** — with the wire cutter between the open jaws (after SW6 learn).
  The ring flashes white, then spins green: WIRE CUTTER OK. Saved in the camera; teach again any time.
- **SW5 OPEN** — jaws open.

Camera red LED: short blink every 2 s = fine, fast blink = camera not working.

## Wire-cutter recognition: how to use it
1. Jaws empty → **SW6** (learn the background).
2. Wire cutter between the jaws → **hold SW4 1.5 s** → screen: WIRE CUTTER OK.
3. From now on **SW4** grips only the wire cutter, whichever way round it lies.
Console: `identify` (no movement), `teach 2` + `name 2 PLIERS` for more objects (4 in total),
`forget all`, `cam match 70` (raise if it grips wrong things, lower if it misses the cutter).
Tested on simulated pictures: wire cutter 86–96 / 100 at every angle, pliers ≤ 57, other shapes ≤ 5.

## 4. First-time setup (USB console on the Glyph's USB-C, 115200; JP1 open, adapter on)
`help` lists everything. Find the servo ends slowly with `pos 1100`, `pos 1200`… then `set open <us>` and
`set closed <us>`. `preview` shows a small picture from the camera; `cam vflip 1` / `cam hmirror 1` / `cam axis 1`
if needed. Put an object as wide as the open jaws in, `measure`, then `set jaw <px>`. `screen fit` refits the screen.

Safety built in: servo 1000–2000 us, ~2° per 20 ms; ring max 30 %, off while the servo moves; brownout on.

## Not checked on the board yet
The camera firmware has not run on the RHYX-M21-45 yet. After flashing it, run `2_camera/LISTEN_CAMERA.bat`
(JP2 removed) and switch the adapter off and on: the log shows the sensor it found.

## Cooling (Glyph v1.5.0, camera v1.3.1)
- Both chips run at 80 MHz (was 240 MHz).
- Camera: sensor clock halved (10 MHz). The sensor powers down after 10 s with nothing to do and wakes (about 1 s) on grip / learn / teach. `cam sleep <s>` changes it, `cam sleep 0` keeps it always on.
- Glyph: watches its chip temperature (`temp`, also in `status`). 55 C WARM: ring dimmer. 65 C HOT: ring very dim, screen shows HOT and the temperature. 75 C: COOLING - no new grip / teach / learn until it is below 70 C; SW5 (open) always works.
- Servo: after gripping it backs off half the squeeze (still holds, stalls less). With the jaws open and idle for 10 s it stops the servo pulses.
- If a chip still gets too hot to touch, that is wiring or power, not firmware: check 5V/3V3 and GND, and do not feed 5 V from the GMOD and the adapter at the same time.

## Heat tracking (Glyph v1.5.0)
A small learning model runs on the Glyph. Every second it reads the chip temperature and learns how fast the chip
warms with the servo, the ring light and camera work, and how fast it cools. With that it:
- predicts the temperature one minute ahead (screen: `WARM 57C>61C` = now 57 C, in a minute 61 C);
- dims the ring early when the prediction says WARM or HOT, before the chip gets there;
- refuses a grip (screen `COOL FIRST`) when the chip is already warm and holding a grip would pass 75 C within a minute;
- saves what it learned every 5 minutes, so after a restart it already knows this gripper.
It is trusted after about 2 minutes of use and good after about 10. Console: `heat` shows the prediction,
where the chip would settle idle / holding a grip, and what heats it most; `heatreset` starts learning again.
The camera chip (classic ESP32) has no usable temperature sensor, so only the Glyph chip is tracked.
Tested on the PC against simulated chips (source/tests/heat_test.c): 12 of 12 pass, 60 s predictions within
about 0.1 C of the best possible.

## Power saving (Glyph v1.6.2)
- Screen: redrawn only when something on it changes (was 10 times a second). After 60 s with no activity the
  backlight and the panel go to sleep and the status LED dims to a quarter; any button, command, gripper action or
  heat warning wakes it at once (the button still does its job). `screen idle <s>` changes the time, 0 = never.
  It stays on while the chip is HOT so the warning is visible.
- Buttons, USB console and camera link now sleep until something happens (were checked 50-100 times a second).
- Servo task sleeps when the servo is not moving.
- Camera link check: every 30 s once connected (was 5 s); every 1 s while the camera is missing.
- System tick 100 Hz (was 1000), release build (-O2), the unused PSRAM is no longer switched on.
- `power` shows CPU use per task over 2 s, how many screen redraws, and the screen / servo / LED / temperature state.
- Screen DISABLED by default (v1.6.1): backlight off, panel asleep, nothing drawn, no screen-fit at start-up.
  The status LED (green ready, blue busy, red error) and the ring are the indicators. `screen on` enables it again
  (saved), `screen off` disables it.
- v1.6.2: flash is read at 40 MHz (was 80) so start-up tolerates a weak or noisy 3.3 V supply; PSRAM stays enabled.
  If the Glyph shows "load partition table error" in a loop, its 3.3 V supply is sagging: power the camera, servo and
  LED ring from their own 5 V supply (GND shared), not from the Glyph.
