# Vision Gripper Hub v2.4

Camera-guided servo gripper: a **Glyph S3 Lucid (ESP32-S3)** drives the servo, LED ring, buttons and status LED,
and an **ESP32S-CAM** with an RHYX-M21-45 (GC2145) camera measures and recognises what is between the jaws
(taught objects such as a wire cutter) and tells the Glyph over a UART link.

## Folders
| Folder | What |
|---|---|
| `firmware/glyph` | Glyph firmware v1.6.2: gripping, recognise-then-grip, teach (hold SW4), cooling, AI heat tracking (learning model, 1-min prediction), power saving, screen off by default |
| `firmware/camera` | Camera firmware v1.3.1: measuring, shape signatures, teach / identify / forget, sensor sleep when idle |
| `firmware/shared` | Camera link protocol v2 (`A5 | type | seq | len | payload | CRC-8`, 115200 8N1) |
| `firmware/tests` | PC tests: protocol + vision (`host_test.c`), shape recognition (`shape_test.c`), heat model (`heat_test.c`) |
| `firmware/dino`, `firmware/servotest` | Bring-up tests: screen (dino jump game), servo on D15 |
| `release` | Ready-to-flash images and one-click Windows flashers (`FLASH_ESP32.bat`, `CHECK_LINK.bat`, camera flasher) |
| `tools-gmod-driver` | Installer used for the GMOD (CP2102N) USB-TTL driver on Windows |

## Wiring
| Glyph | Camera / part |
|---|---|
| D14 (GPIO14, TX) | camera IO13 (RX) |
| D13 (GPIO13, RX) | camera IO14 (TX) |
| D15 | servo signal |
| D16 | LED ring DI |
| GND | GND of everything |

Camera, servo and LED ring take **5 V from the main supply, not from the Glyph**. Camera flashing: GMOD TX -> U0R,
RX -> U0T, IO0 to GND at power-on, IO0 free for normal use.

## Build
ESP-IDF v5.3.2. The camera needs `espressif/esp32-camera` v2.0.15 in `firmware/camera/components/esp32-camera`:
```
git clone --branch v2.0.15 https://github.com/espressif/esp32-camera firmware/camera/components/esp32-camera
cd firmware/glyph  && idf.py build
cd firmware/camera && idf.py build
```
PC tests: `cd firmware/tests && gcc -O2 -I../glyph/main heat_test.c ../glyph/main/heatmodel.c -lm -o heat_test && ./heat_test`

## Notes
- Glyph PSRAM must stay enabled; flash is read at 40 MHz for a tolerant start-up.
- If the Glyph loops with "load partition table error", its 3.3 V supply is sagging: take the camera / servo / ring
  off the Glyph's power.
- Not yet confirmed on hardware: camera link (CHECK_LINK), recognition on the real camera, v1.6.x power saving.
