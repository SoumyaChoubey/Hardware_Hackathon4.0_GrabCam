# Board fact sheet: Glyph S3 Lucid on the Vision Gripper Hub v2.4

**Firmware target:** the ESP32-S3 on the Glyph S3 Lucid LCD Development Board (PCBCupid GD008), part **U1** of the Vision Gripper Hub carrier board, revision **v2.4**.

Board files: `gripper_hub_v2_4_gerbers.zip` (revision v2.4, 17 December 2026). Every carrier-board connection in this sheet was read back from the copper layers of those Gerber files and matches the KiCad netlist.

This board has a second microcontroller, the **ESP32S-CAM (U2)**. It runs its own, separate firmware, described in its own fact sheet. This sheet covers only the Glyph. The Glyph S3 Lucid LCD is one board: its 0.91-inch LCD, 3 buttons and RGB LED are soldered on the Glyph itself and wired inside it to its ESP32-S3. The carrier board adds only the servo, the LED ring, the camera link and power. The camera reaches the servo and the ring only by sending messages to the Glyph over the camera link.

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
- If a feature needs a pin, bus, address, timing or value that this sheet does not give, **stop and ask the user. Do not guess**, and do not copy pin numbers from other ESP32-S3 boards.
- Questions already known to be open are listed in section 7.

## 1. Chip and module

| Item | Fact |
|---|---|
| MCU | ESP32-S3, dual-core Xtensa LX7, up to 240 MHz, 3.3 V logic |
| Module | ESP32-S3-MINI-1 marked **MCN4R2** on this board (read from the user's photo of the module) |
| Memory | **4 MB flash and 2 MB PSRAM** (the N4R2 variant). The PSRAM is inside the module and uses no extra GPIOs. PCBCupid's web page lists 8 MB flash and no PSRAM, which is a different variant: go by the module fitted. |
| Board faces | Module side: ESP32-S3-MINI-1, USB-C, RESET and BOOT buttons, power slide switch, GLINK connector. Other side (display side): the integrated colour display (I2C) and the 3 push buttons. |
| Toolchain | ESP-IDF, target `esp32s3`, FreeRTOS |
| Programming and console | The Glyph's own USB-C, native USB Serial/JTAG |
| Supply | 5 V into the Glyph's VBUS pin from the board's adapter through link JP1, or from its own USB-C. The Glyph's LDO makes 3.3 V (900 mA peak). |

## 2. Pins this firmware may use

### 2a. Wired on the carrier board (read from the v2.4 Gerbers)

| GPIO | Glyph label | Direction | Function | Connects to | Net |
|---|---|---|---|---|---|
| GPIO13 | D13 | input | UART RX of the camera link | ESP32S-CAM IO14 (the camera's TX) | CAM_TX |
| GPIO14 | D14 | output | UART TX of the camera link | ESP32S-CAM IO13 (the camera's RX) | CAM_RX |
| GPIO15 | D15 | output | Servo PWM | J2 pin S, MG995 servo signal | SERVO |
| GPIO16 | D16 | output | LED ring data | J4 DIN, 16-LED WS2812B ring | LED |

### 2b. Inside the Glyph S3 Lucid LCD board (U1's own internal wiring)

These connections are inside U1, made by PCBCupid on the Glyph board. The display is integrated on the Glyph (soldered on the face opposite the module and wired to its ESP32-S3); it is **not an external display**, and nothing on the carrier board connects to it. The user has confirmed that **on this board the display talks I2C**. PCBCupid's web documentation describes an SPI TFT on GPIO35/36/21/12/42/41 instead; that does not match this board, so **do not use those SPI display settings**. Other GPIO numbers are from PCBCupid's pinout and Arduino board definition for the S3 Lucid (battery sense on GPIO11).

| GPIO | Function | Notes |
|---|---|---|
| GPIO4 (SDA), GPIO5 (SCL) | Integrated colour display, **I2C** (confirmed by the user on this board) | inside U1; the Glyph's I2C bus, also wired to its GLINK connector and its SDA/SCL header pads. Confirm the display answers on this pair with an I2C scan before use (section 7) |
| GPIO33 | Integrated RGB LED (1 x WS2812-type, NeoPixel) | inside U1 only |
| GPIO0 | BOOT button (module side of the Glyph) | strapping pin: read it only after boot, never drive it |
| GPIO19, GPIO20 | USB D-, D+ (USB Serial/JTAG console) | do not reconfigure |
| GPIO39 | Push button SW4 beside the display | inside U1; input with pull-up, reads LOW when pressed (from a community game for the S3 Lucid: confirm on the board) |
| GPIO38 | Push button SW5 beside the display | inside U1; input with pull-up, reads LOW when pressed (confirm on the board) |
| GPIO40 | Push button SW6 beside the display | inside U1; input with pull-up, reads LOW when pressed (confirm on the board) |
| GPIO11 | LiPo battery voltage sense | inside U1 only; no battery is used in this project |

## 3. Functions and limits

### Camera link (UART to the ESP32S-CAM)

- Use any free UART controller (for example UART1) and **set both pins explicitly: RX = GPIO13, TX = GPIO14.** UART1's default pins (GPIO17, GPIO18) are not wired on this board.
- Wiring: direct copper tracks a few centimetres long, 3.3 V logic at both ends, crossed (Glyph TX to camera RX, camera TX to Glyph RX). No level shifter, no series resistors, no RTS/CTS flow control.
- Baud rate: **115200, 8N1** is the baseline for both firmwares. Both sides must match. A faster rate is possible over these short tracks but must be tested on the board.
- Throughput at 115200: about 11.5 KB/s. Send results (class, measured width, status), not images: one 160 x 80 RGB565 picture (25.6 KB) would take over 2 seconds.
- The message format is not fixed by the hardware. See the open questions.
- The camera's TX line can toggle while the camera boots. Ignore received bytes until a valid start of frame and checksum.

### Servo (J2, Tower Pro MG995)

- 50 Hz PWM on GPIO15 (LEDC). Start with 1000 to 2000 us pulses and widen only after checking the gripper's mechanical end stops.
- The servo is powered from the board's 5 V rail, not from the Glyph. The signal is 3.3 V.
- Start the servo PWM as early as possible in startup so the servo receives a steady pulse.
- **Move slowly: no more than about 2 degrees every 20 ms.** Close only to the width the camera measured, then stop pushing. These limits keep the 2 A adapter from dipping.
- There is no position or current feedback from the servo.

### LED ring (J4, 16-LED WS2812B Ring with 3-Pin JST)

- 16 WS2812B LEDs, GRB colour order, 800 kHz one-wire protocol, on GPIO16 (RMT peripheral).
- The ring runs on 5 V; its data comes straight from the Glyph at 3.3 V with no level shifter. Most rings accept this.
- Full white draws about 1 A (16 x about 60 mA). **Cap brightness at 25 to 30 %, and dim the ring while the servo moves.**

### Integrated display (inside U1)

- A small colour display soldered on the Glyph S3 Lucid LCD board and wired inside it to the ESP32-S3. It is not an external display and does not use any carrier-board pin.
- **Interface: I2C** (confirmed by the user on this board). Expected on the Glyph's I2C bus, SDA = GPIO4 and SCL = GPIO5: confirm with an I2C scan before writing the driver.
- **Not known yet, ask the user (do not guess):** the display controller chip, its I2C address, its resolution, and whether it needs a reset or power-enable pin.
- Do not use the SPI display pins and ST7735 settings in PCBCupid's web documentation: they describe a different display.

### Power

- The DC adapter 5v 2Amps, through the DC jack on J1, feeds everything: the MG995 servo, the 16-LED ring, the ESP32S-CAM (including its Wi-Fi transmit bursts) and the Glyph (through JP1).
- There is no current sensing, no supply-voltage sensing and no power-good signal on this board.
- The servo is the largest load. With the servo and LED ring limits in the Glyph fact sheet (section 3), the worst case stays near 2 A. A reset of the Glyph or the camera while the servo moves means the supply dipped; it is not a firmware bug. Keep the brownout detector enabled.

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

The firmware cannot see or control: the state of JP1 and JP2, whether the adapter is on, the servo's position, or whether the ring is connected.

| Setup | JP1 (Glyph 5 V link) | JP2 (camera BOOT link) | Adapter | Glyph USB-C |
|---|---|---|---|---|
| Normal running | bridged | open | on | unplugged |
| Flashing or debugging the Glyph | **open** | open | **on** | plugged into the PC |
| Flashing the camera | either | **bridged** | on | either |

Keep the adapter on whenever the Glyph runs from its USB-C with JP1 open. Otherwise the Glyph drives signals into an unpowered camera and ring.

## 5. Reserved: do not use

| Pin(s) | Why |
|---|---|
| D17 (GPIO17), D18 (GPIO18), D1 (GPIO1), D2 (GPIO2), D6 to D10 (GPIO6 to GPIO10), MISO (GPIO37), uTx (GPIO43), uRx (GPIO44) | Not wired on this board; nothing is connected to them. |
| SDA (GPIO4), SCL (GPIO5) header pads | Not wired on this board. Inside U1 they are the I2C bus of the integrated display and the GLINK connector (not used here); use them only for the display. |
| SCK (GPIO35), MOSI (GPIO36) header pads | Not wired on this board. |
| GPIO12, GPIO21, GPIO41, GPIO42 | Not on the header. PCBCupid's documentation ties them to an SPI display that this board does not have, so their use inside the Glyph is unconfirmed: do not use. |
| RESET, EN, +BATT, VBUS, +3.3V | Reset and power pins, not GPIO. VBUS is the 5 V input from JP1. |
| GPIO0, GPIO3, GPIO45, GPIO46 | ESP32-S3 strapping pins (GPIO0 is also the BOOT button). |
| GPIO19, GPIO20 | USB. |
| GPIO26 to GPIO32 | The module's flash and PSRAM interface. |

## 6. Flashing and logs (for the build, flash and validate steps)

- Flash and read logs over the Glyph's USB-C (USB Serial/JTAG). esptool resets the chip automatically over this port.
- Before the USB-C cable goes in: **JP1 open, adapter on.** Ask the user to confirm both before flashing.
- First flash only: if the port does not appear or flashing will not start, hold BOOT while plugging in the USB-C cable. BOOT is on the module side, which faces the carrier once the Glyph is mounted, so do this first flash before the Glyph is soldered in.
- What a serial check can prove on this board: the servo, the ring and the Glyph's integrated display give no electrical feedback, so their behaviour must be confirmed by the user watching the board. The camera link can be checked over serial if the camera firmware answers.

## 7. Open questions (ask the user; do not guess)

1. The integrated display: controller chip, I2C address and resolution. Run an I2C scan on SDA GPIO4 / SCL GPIO5 first; if nothing answers there, ask the user which pins the display uses.
2. Which of the three buttons (GPIO38, 39, 40) should do what in this project, and confirm they read LOW when pressed.
3. The message format on the camera link (frame layout, checksum, which side starts an exchange), and the baud rate if not 115200.
4. Servo pulse widths for "open" and "fully closed" on the built gripper, and which direction closes it.
5. How a produce width measured by the camera maps to a servo position.

## 8. All 28 Glyph pads on this board

Pad numbers and labels are from the PCBCupid GD008 footprint. GPIO numbers are from PCBCupid's Glyph S3 Lucid pinout and match the numbers printed on the display side of the user's Glyph. The printed labels were read from the user's photos of both faces.

| Pad | Footprint label | Printed on module side | Printed on display side | GPIO | On this board |
|---|---|---|---|---|---|
| 1 | RESET | RST | RST | - | not wired on this board |
| 2 | +3.3V | 3V3 | covered in photo | - | not wired on this board |
| 3 | +3.3V | 3V3 | covered in photo | - | not wired on this board |
| 4 | GND | GND | covered in photo | - | GND (common ground); net GND |
| 5 | D13 | D13 | covered in photo | GPIO13 | ESP32S-CAM IO14 (camera TX); net CAM_TX |
| 6 | D14 | D14 | 14 | GPIO14 | ESP32S-CAM IO13 (camera RX); net CAM_RX |
| 7 | D15 | D15 | 15 | GPIO15 | J2 S, servo signal; net SERVO |
| 8 | D16 | D16 | 16 | GPIO16 | J4 DIN, LED ring data; net LED |
| 9 | D17 | D17 | 17 | GPIO17 | not wired on this board |
| 10 | D18 | D18 | 18 | GPIO18 | not wired on this board |
| 11 | SCK | SCK | 35 | GPIO35 | not wired on this board |
| 12 | MOSI | MO | 36 | GPIO36 | not wired on this board |
| 13 | MISO | MI | 37 | GPIO37 | not wired on this board |
| 14 | uRx | RX | 44 | GPIO44 | not wired on this board |
| 15 | uTx | TX | 43 | GPIO43 | not wired on this board |
| 16 | GND | GND | GND | - | GND (common ground); net GND |
| 17 | +BATT | BAT | B+ | - | not wired on this board |
| 18 | EN | EN | EN | - | not wired on this board |
| 19 | VBUS | USB | 5V | - | JP1, then the +5V rail; net VBUS_G |
| 20 | D10 | A10 | 10 | GPIO10 | not wired on this board |
| 21 | D9 | A9 | 9 | GPIO9 | not wired on this board |
| 22 | D8 | A8 | 8 | GPIO8 | not wired on this board |
| 23 | D7 | A7 | 7 | GPIO7 | not wired on this board |
| 24 | D6 | A6 | 6 | GPIO6 | not wired on this board |
| 25 | D2 | A2 | 2 | GPIO2 | not wired on this board |
| 26 | D1 | A1 | 1 | GPIO1 | not wired on this board |
| 27 | SDA | SDA | SDA | GPIO4 | not wired on this board (inside the Glyph: I2C bus of the integrated display and GLINK) |
| 28 | SCL | SCL | SCL | GPIO5 | not wired on this board (inside the Glyph: I2C bus of the integrated display and GLINK) |
