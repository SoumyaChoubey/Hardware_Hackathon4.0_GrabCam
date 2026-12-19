# Board fact sheet: ESP32S-CAM on the Vision Gripper Hub v2.4

**Firmware target:** the ESP32 on the ESP32S-CAM with RHYX-M21-45 Camera Module, part **U2** of the Vision Gripper Hub carrier board, revision **v2.4**. The module is mounted under the board, lens facing down.

Board files: `gripper_hub_v2_4_gerbers.zip` (revision v2.4, 17 December 2026). Every carrier-board connection in this sheet was read back from the copper layers of those Gerber files and matches the KiCad netlist.

This board has a second microcontroller, the **Glyph S3 Lucid LCD board (U1, ESP32-S3)**. It runs its own, separate firmware, described in its own fact sheet. This sheet covers only the camera. The camera is **not** wired to the servo, the LED ring or the Glyph's integrated display: its only connections are the UART link to the Glyph and its programming port. Anything the gripper should do must be sent to the Glyph as a message.

## Components on this board (complete list)

These are the only parts on the board. Names and codes are exactly as listed in the PCBCupid event shop.

| Ref | Component | Code | Qty | How it is fitted |
|---|---|---|---|---|
| U1 | Glyph S3 Lucid LCD Development Board (Wi-Fi & Bluetooth with BMS & LCD display) | GD008 | 1 | on top of the board, screen facing up, 5 mm above it; its module and USB-C face the board |
| U2 | ESP32S-CAM with RHYX-M21-45 Camera Module | - | 1 | soldered under the board, lens facing down |
| J2 | Tower Pro MG995 High-Torque Digital Servo Motor | GEA005 | 1 | servo lead plugs onto the J2 pins (S, +, -) |
| J4 | 16-LED WS2812B Ring with 3-Pin JST | - | 1 | its 3 wires are soldered into J4 (DIN, 5V, GND) |
| J1 | DC JACK WITH TERMINAL | GEC018 | 1 | wired to J1 (+5V, GND) |
| - | DC adapter 5v 2Amps | GEP008 | 1 | plugs into the DC jack |
| J5 | GMOD USB to TTL Serial Converter (USB Type-C) | GM007 | 1 | joined to the J5 pins with jumper wires, only to flash the camera |
| C1, C2 | 220 uF 50 V Through-Hole Capacitor | GEE022 | 2 | soldered on the 5 V rail |
| U1, J2, J5, JP1, JP2 | 2x40 Male Pin Header | GEC035 | cut to length | soldered |
| J5, JP1, JP2 | Female-to-Female Jumper Wire | GEC023 | as needed | GMOD to J5; one across JP1; one across JP2 when flashing the camera |

The display, the 3 buttons, the RGB LED and the GLINK connector are part of the Glyph S3 Lucid LCD board (U1): they are soldered on the Glyph and wired inside it to its ESP32-S3. The flash LED, red LED and microSD slot are part of the ESP32S-CAM board (U2). None of them is a separate part or an external module, and the carrier board does not connect to any of them.

## Rule for this firmware

- **Use only the pins listed in section 2.** Every other pin is either not wired on this board or reserved (section 5).
- If a feature needs a pin, bus, address, timing or value that this sheet does not give, **stop and ask the user. Do not guess.**
- Questions already known to be open are listed in section 7.

## 1. Chip and module

| Item | Fact |
|---|---|
| MCU | ESP32 (the "ESP32-S" module on the ESP32S-CAM board), dual-core Xtensa LX6, 240 MHz, 3.3 V logic |
| Memory | Usually 4 MB flash and 4 MB usable PSRAM on these boards. **Confirm** from the boot log or `esptool flash_id` before relying on it. |
| Camera | **OV3660** sensor (3 MP), read from the camera ribbon on the user's board: 'TY-OV3660-21MM-V3.0'. The shop listing names a RHYX-M21-45 (GC2145) module, but the fitted one is OV3660: go by the board. Parallel (DVP) interface. |
| Toolchain | ESP-IDF, target `esp32`, FreeRTOS; the `esp32-camera` component with OV3660 support enabled; PSRAM enabled |
| Programming and console | UART0 (U0T = GPIO1, U0R = GPIO3) through the GMOD USB to TTL Serial Converter (GM007) on J5. No automatic reset or boot: see section 6. |
| Supply | 5 V from the board's rail into the module's 5V pin; the module makes its own 3.3 V |

## 2. Pins this firmware may use

### 2a. Wired on the carrier board (read from the v2.4 Gerbers)

| GPIO | Module pin | Direction | Function | Connects to | Net |
|---|---|---|---|---|---|
| GPIO13 | IO13 | input | UART RX of the camera link | Glyph GPIO14 (the Glyph's TX) | CAM_RX |
| GPIO14 | IO14 | output | UART TX of the camera link | Glyph GPIO13 (the Glyph's RX) | CAM_TX |
| GPIO1 | U0T | output | UART0 TX: console and programming | J5 RX, to the GMOD | PROG_TX |
| GPIO3 | U0R | input | UART0 RX: console and programming | J5 TX, from the GMOD | PROG_RX |
| GPIO0 | IO0 | (camera clock) | Camera XCLK and boot strap. JP2 ties it to GND for download mode. | JP2 | BOOT |

### 2b. Built into the ESP32S-CAM board itself (part of U2, not separate parts)

The camera pins below are the standard layout of this type of camera board (the `CAMERA_MODEL_AI_THINKER` pin set in `esp32-camera`). If the camera probe fails at startup, stop and ask the user.

| Camera signal | GPIO | Camera signal | GPIO |
|---|---|---|---|
| PWDN | GPIO32 | D7 (Y9) | GPIO35 |
| RESET | not connected (-1) | D6 (Y8) | GPIO34 |
| XCLK | GPIO0 | D5 (Y7) | GPIO39 |
| SIOD (SCCB data) | GPIO26 | D4 (Y6) | GPIO36 |
| SIOC (SCCB clock) | GPIO27 | D3 (Y5) | GPIO21 |
| VSYNC | GPIO25 | D2 (Y4) | GPIO19 |
| HREF | GPIO23 | D1 (Y3) | GPIO18 |
| PCLK | GPIO22 | D0 (Y2) | GPIO5 |

| GPIO | Built-in part | Notes |
|---|---|---|
| GPIO4 | Built-in white flash LED, high = on | very bright; it faces down beside the lens, near the LED ring |
| GPIO33 | Built-in red status LED, low = on | |

## 3. Functions and limits

### Camera

- The OV3660 has a **hardware JPEG encoder**: `PIXFORMAT_JPEG` and `PIXFORMAT_RGB565` both work. JPEG suits sending pictures; RGB565 suits processing pixels on the chip.
- Put frame buffers in PSRAM. For RGB565, keep the frame size at VGA (640 x 480) or smaller: one VGA RGB565 frame is 600 KB.
- The camera faces down, away from the board. Which edge of the picture faces the gripper jaws is not fixed by the board: set `vflip` and `hmirror` after a test shot (section 7).
- Lighting comes from the LED ring, which the **Glyph** controls. To change the light, send the Glyph a message. The built-in flash LED on GPIO4 is extra light; if used at all, drive it with PWM (LEDC) at low duty.

### Camera link (UART to the Glyph)

- Use UART1 or UART2 and **set both pins explicitly: RX = GPIO13, TX = GPIO14.** Their default pins would break this board: UART2 defaults to GPIO16/17 (the PSRAM) and UART1 to GPIO9/10 (the flash).
- Wiring: direct copper tracks a few centimetres long, 3.3 V logic at both ends, crossed (Glyph TX to camera RX, camera TX to Glyph RX). No level shifter, no series resistors, no RTS/CTS flow control.
- Baud rate: **115200, 8N1** is the baseline for both firmwares. Both sides must match. A faster rate is possible over these short tracks but must be tested on the board.
- Throughput at 115200: about 11.5 KB/s. Send results (class, measured width, status), not images: one 160 x 80 RGB565 picture (25.6 KB) would take over 2 seconds.
- The message format is not fixed by the hardware. See the open questions.
- GPIO14 can toggle while this chip boots; the Glyph is told to ignore bytes until a valid frame.

### Built-in microSD slot

- **Do not use the ESP32S-CAM's microSD slot** or any SD/SDMMC driver; no card is fitted. The slot shares GPIO13 and GPIO14 (the camera link) and GPIO2, GPIO4, GPIO12 and GPIO15.

### Wi-Fi

- Built into the ESP32S-CAM. Its transmit bursts draw from the shared 5 V 2 A supply.

### Power and reset

- The DC adapter 5v 2Amps, through the DC jack on J1, feeds everything: the MG995 servo, the 16-LED ring, the ESP32S-CAM (including its Wi-Fi transmit bursts) and the Glyph (through JP1).
- There is no current sensing, no supply-voltage sensing and no power-good signal on this board.
- The servo is the largest load. With the servo and LED ring limits in the Glyph fact sheet (section 3), the worst case stays near 2 A. A reset of the Glyph or the camera while the servo moves means the supply dipped; it is not a firmware bug. Keep the brownout detector enabled.
- **No reset line:** the GND/R pin is left unconnected (it is reset on newer boards of this type), and the board's reset button faces the carrier board. The only resets are switching the adapter off and on, or `esp_restart()` in firmware.

## 4. Wiring and peripherals (whole board)

```
DC adapter 5v 2Amps -> DC jack -> J1 --+-- +5V rail --> J2 MG995 servo (+), J4 ring (5V), ESP32S-CAM 5V pin
                                        +-- C1 220 uF (beside J2), C2 220 uF (beside the camera)
                                        +-- JP1 link --> Glyph VBUS pin (5 V in)
GND is common to every part.

Glyph GPIO14 (D14, TX) ----> ESP32S-CAM IO13 (RX)      net CAM_RX
Glyph GPIO13 (D13, RX) <---- ESP32S-CAM IO14 (TX)      net CAM_TX
Glyph GPIO15 (D15) --------> J2 S   (MG995 servo signal)     net SERVO
Glyph GPIO16 (D16) --------> J4 DIN (16-LED WS2812B ring)   net LED
J5 (GMOD USB-TTL) TX ------> ESP32S-CAM U0R (GPIO3)    net PROG_RX
J5 (GMOD USB-TTL) RX <------ ESP32S-CAM U0T (GPIO1)    net PROG_TX
JP2 link: ESP32S-CAM IO0 to GND (camera download mode)  net BOOT
J5 VBUS and VDD go nowhere: the GMOD never powers the board.
Glyph's integrated display (I2C), 3 buttons, RGB LED: inside U1 only, no carrier-board wiring.
```

The firmware cannot see or control: the state of JP1 and JP2, whether the adapter is on, or anything on the Glyph's side.

| Setup | JP1 (Glyph 5 V link) | JP2 (camera BOOT link) | Adapter | Glyph USB-C |
|---|---|---|---|---|
| Normal running | bridged | open | on | unplugged |
| Flashing or debugging the Glyph | **open** | open | **on** | plugged into the PC |
| Flashing the camera | either | **bridged** | on | either |

Keep the adapter on whenever the Glyph runs from its USB-C with JP1 open. Otherwise the Glyph drives signals into an unpowered camera and ring.

## 5. Reserved: do not use

| Pin(s) | Why |
|---|---|
| GPIO0 | Camera clock (XCLK) and boot strap. Never use it as a GPIO. The camera cannot capture while JP2 is bridged. |
| GPIO2, GPIO12, GPIO15 | On the module's header but not wired on this board. Strapping pins: GPIO12 must stay low at boot or the flash voltage is wrong. |
| GPIO16, GPIO17 | PSRAM. |
| GPIO6 to GPIO11 | SPI flash. |
| GPIO4 | Flash LED only. |
| GPIO33 | Red LED only. |
| Camera bus pins in section 2b | Camera only. |
| Module pins 3V3, VCC, GND/R | Not wired on this board. |

## 6. Flashing and logs (for the build, flash and validate steps)

The GMOD on J5 has no DTR/RTS lines on this board, so esptool cannot reset the camera or put it into download mode. **Each flash needs the user's hands.** Ask the user to do steps 1, 2 and 4 and wait for their confirmation.

1. With the adapter off, bridge **JP2** (IO0 to GND). Switch the adapter on: the camera starts in download mode.
2. Connect the GMOD to J5 with 5 female-to-female jumper wires, label to label (VBUS, VDD, TX, RX, G), then plug the GMOD into the PC.
3. Flash with esptool's reset steps turned off: `--before no_reset --after no_reset` (esptool v4) or `--before no-reset --after no-reset` (esptool v5). Default 115200 baud.
4. To run the new firmware: unplug the GMOD, switch the adapter off, remove JP2, switch the adapter on.
5. To read logs: plug the GMOD back in after the adapter is on, and open UART0 at 115200.

## 7. Open questions (ask the user; do not guess)

1. The exact flash and PSRAM sizes (read them from the boot log).
2. Image orientation: `vflip` and `hmirror` settings, and which edge of the picture faces the gripper jaws.
3. The frame size and pixel format the vision code needs.
4. The message format on the camera link (frame layout, checksum, which side starts an exchange), and the baud rate if not 115200. It must match the Glyph firmware.
5. Whether to use the flash LED at all.
6. Whether to use Wi-Fi, and the network credentials if so.

## 8. All 16 ESP32S-CAM pads on this board

Pad numbers follow the camera-board footprint used on the board (pads 1 to 8 on one header row, 9 to 16 on the other).

| Pad | Module pin | GPIO | On this board |
|---|---|---|---|
| 1 | IO4 | GPIO4 | not wired on this board (built-in flash LED) |
| 2 | IO2 | GPIO2 | not wired on this board (strapping pin) |
| 3 | IO14 | GPIO14 | Glyph GPIO13 (Glyph RX); net CAM_TX |
| 4 | IO15 | GPIO15 | not wired on this board (strapping pin) |
| 5 | IO13 | GPIO13 | Glyph GPIO14 (Glyph TX); net CAM_RX |
| 6 | IO12 | GPIO12 | not wired on this board (strapping pin) |
| 7 | GND | - | GND (common ground); net GND |
| 8 | 5V | - | +5V rail; net +5V |
| 9 | GND/R | - | not wired on this board (reset on newer boards) |
| 10 | U0T | GPIO1 | J5 RX (GMOD); net PROG_TX |
| 11 | U0R | GPIO3 | J5 TX (GMOD); net PROG_RX |
| 12 | VCC | - | not wired on this board |
| 13 | GND | - | GND (common ground); net GND |
| 14 | IO0 | GPIO0 | JP2, then GND when bridged; net BOOT |
| 15 | IO16 | GPIO16 | not wired on this board (PSRAM) |
| 16 | 3V3 | - | not wired on this board |
