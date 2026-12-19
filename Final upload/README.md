# GrabCam: a camera with fingers

**Hardware Hackathon 4.0 · Team 73 · Projects by Laksh**

People usually build an arm and then put a camera on it. But the camera was always the part that decides. So we put vision first: **GrabCam is a small camera module that looks at a thing, decides if it is the right one, and only then closes its three fingers.** It can sit under a shelf, over a belt, on a bench, on a stick, or on a robot arm.

- **Sees:** an ESP32 camera with a ring of 16 lights
- **Decides:** recognition runs on the camera board itself. No internet, no cloud, no laptop
- **Grabs:** one servo and a spiral disc move three fingers together
- **Learns:** show it an object, hold one button for 1.5 seconds, and it knows it



## Presentation
### ▶ [Meet GrabCam](https://soumyachoubey.github.io/Hardware_Hackathon4.0_GrabCam/)
Our interactive 3D presentation. Use the ← and → keys to move through it.

Offline copy: download [`index.html`](index.html) and open it in a browser.

## Contents
[Presentation](#presentation) · [Problem](#problem) · [Who it is for](#who-it-is-for) · [How it works](#how-it-works) · [Pictures](#pictures) · [Hardware and BOM](#hardware-and-bom) · [Wiring](#wiring) · [PCB](#pcb) · [CAD](#cad-files) · [Firmware](#firmware) · [FirmGen](#firmgen) · [Build it](#build-it-yourself) · [Use it](#how-to-use-it) · [Tests](#what-we-tested) · [Limitations](#limitations) · [Next](#what-comes-next)

## Problem
Sorting and picking by hand needs eyes first and hands second. The usual answer is a robot arm with a camera added to its wrist. That means programming every move, fitting a camera, making the two work together, and bolting it to one place. When the job changes, much of that work starts again.

We asked: what if the camera is the product, and the fingers are the add-on?


## Who it is for
- **Small workshops:** hold or pick the right part or tool
- **Small farms and packing tables:** keep bad fruit out
- **Shops and stores:** check items one by one
- **Makers and labs:** a ready "eye and hand" to mount on any arm or stand

## How it works
1. **Learn the empty view.** The camera remembers the picture with nothing between the fingers.
2. **Look.** The ring lights up and the camera takes a new picture. The object is whatever is different from the empty view.
3. **Decide.** The camera describes the outline of the object along its longest side: length, width, area and 12 slices. Because of this, it does not matter which way the object lies. It compares this with the objects you taught it (up to 4) and gives a score from 0 to 100.
4. **Grab or leave.** If it is the taught object, the Glyph closes the fingers to the measured width. If not, the fingers stay open.

A small learning model on the Glyph also tracks heat. It learns how fast the chip warms up, predicts the temperature one minute ahead, and slows down before it gets too hot.

```
 camera + 16 lights            UART, 115200 baud             servo + spiral disc
 ESP32S-CAM  ------------------------------------>  Glyph S3  ---------------->  3 fingers
 sees, measures, recognises        (protocol v2, CRC-8)      moves, lights, safety
```

## Pictures
| | | |
|---|---|---|
| ![Side view](pictures/side_view.jpg) | ![Lifting a pack](pictures/lifting_a_pack.jpg) | ![With a laptop](pictures/with_laptop.jpg) |

Product visuals: how GrabCam will look and work when finished. The ring light, the lift and the laptop view are still being built.

## Hardware and BOM
| Part | Qty | Used for |
|---|---|---|
| Vision Gripper Hub PCB v2.4 (70 x 58 mm, 2 layers) | 1 | Our own board: joins everything |
| PCBCupid Glyph S3 Lucid LCD (ESP32-S3) | 1 | Servo, light ring, buttons, safety |
| ESP32S-CAM with RHYX-M21-45 camera (GC2145) | 1 | Sees, measures and recognises |
| Tower Pro MG995 servo with round horn | 1 | Moves the fingers |
| WS2812B ring with 16 LEDs | 1 | Light for the camera and status |
| Capacitor 220 uF, 50 V | 2 | Keeps the 5 V steady when the servo starts |
| 5 V 2 A adapter with DC jack terminal | 1 | Power |
| PCBCupid G-MOD (USB to serial) | 1 | Only to flash the camera |
| Header pins | 1 set | Servo, camera flashing, jumpers |
| M3 screw, 14 mm (cut from 25 mm) | 10 | Servo 4, lid 2, arm plate 4 |
| M3 screw, 19 mm (cut from 25 mm) | 2 | Camera arm |
| M2 x 6 mm screw | 4 | Servo horn to spiral disc |
| Hex bolt and nut | 3 | One for each finger |
| Cable ties | 4 | Light ring and cables |
| PLA | about 320 cm³ if printed solid, less with infill | Printed parts |
| Clear acrylic plate | 1 | Top plate in our build (the printed arm plate also fits) |

## Wiring
The PCB makes the camera links itself. Only the servo, the ring and the power are connected with wires.

| Glyph S3 pin | Goes to | Board connector |
|---|---|---|
| D13 (GPIO13, RX) | Camera IO14 (TX) | on the PCB |
| D14 (GPIO14, TX) | Camera IO13 (RX) | on the PCB |
| D15 (GPIO15) | Servo signal (orange) | J2: S, +, G |
| D16 (GPIO16) | LED ring DIN | J4: DIN, 5V, GND |
| GND | Common ground | all |

| Connector | What it is | Rule |
|---|---|---|
| J1 | 5 V power in: **+5V, GND** | No reverse protection. Check + and - before power |
| J5 | G-MOD for flashing the camera: TX, RX, G | Match the labels. Leave VBUS and VDD empty |
| JP1 | Feeds 5 V to the Glyph | **Open while USB-C is plugged into the Glyph** |
| JP2 | Camera upload mode | Closed only while flashing the camera |

## PCB
Our own 2-layer board, **Vision Gripper Hub v2.4**, 70 x 58 mm. The Glyph sits on the front with its screen up. The camera sits on the back, looking at the object.


| Files | Link |
|---|---|
| KiCad project (board, schematic, libraries) | [`pcb/kicad`](pcb/kicad) |
| Gerber + drill files, ready to order | [`gripper_hub_v2_4_gerbers.zip`](pcb/gerbers/gripper_hub_v2_4_gerbers.zip), or single files in [`pcb/gerbers`](pcb/gerbers) |
| Schematic | [PDF](pcb/gripper_hub_v2_4_schematic.pdf) |
| Full parts list with positions | [CSV](pcb/gripper_hub_v2_4_BOM.csv) |

The KiCad design rule check finds 0 violations and 0 unconnected pads ([report](pcb/kicad/drc_report.txt)).

## CAD files
All parts are printed in PLA. STEP files are for editing, STL files are ready to print.

| Part | Print | What it does | STEP | STL |
|---|---|---|---|---|
| Palm | 1 | Base that holds the 3 fingers | [STEP](cad/step/palm.step) | [STL](cad/stl/palm_x1.stl) |
| Lid | 1 | Holds the servo, closes the palm | [STEP](cad/step/lid.step) | [STL](cad/stl/lid_x1.stl) |
| Finger | 3 | Ribbed finger (talon) | [STEP](cad/step/finger.step) | [STL](cad/stl/finger_x3.stl) |
| Slider | 3 | Carries a finger in and out | [STEP](cad/step/slider.step) | [STL](cad/stl/slider_x3.stl) |
| Spiral disc | 1 | Turns and moves all 3 fingers together | [STEP](cad/step/spiral_disc.step) | [STL](cad/stl/spiral_disc_x1.stl) |
| Horn plate | 1 | Joins the servo horn to the disc | [STEP](cad/step/horn_plate.step) | [STL](cad/stl/horn_plate_x1.stl) |
| Servo spacers | 1 | Set the height of the servo | [STEP](cad/step/servo_spacers.step) | [STL](cad/stl/servo_spacers_x1.stl) |
| Camera frame | 1 | Holds the board and the light ring | [STEP](cad/step/camera_frame.step) | [STL](cad/stl/camera_frame_x1.stl) |
| Board arm | 1 | Joins the camera frame to the lid | [STEP](cad/step/board_arm.step) | [STL](cad/stl/board_arm_x1.stl) |
| Arm plate | 1 | Optional mount for a robot arm | [STEP](cad/step/arm_plate.step) | [STL](cad/stl/arm_plate_x1.stl) |

Half a turn of the spiral disc moves the fingers from 52 mm to 18 mm from the centre. So it holds round things from about 36 to 104 mm wide. The screw holes in the palm and the lid are 2.7 mm, so M3 screws cut their own thread and need no nuts.

## Firmware
| Folder | What is in it |
|---|---|
| [`firmware/glyph`](firmware/glyph) | Glyph S3, v1.6.2: grip, recognise then grip, teach, heat tracking, power saving |
| [`firmware/camera`](firmware/camera) | Camera, v1.3.1: measuring, shape recognition, teach, identify, forget |
| [`firmware/shared`](firmware/shared) | The link between the two boards: protocol v2 with CRC-8 |
| [`firmware/tests`](firmware/tests) | Tests that run on a PC |
| [`firmware/dino`](firmware/dino), [`firmware/servotest`](firmware/servotest) | Bring-up tests for the screen and the servo |
| [`release`](release) | Ready-made images and one-click flashers for Windows. See [`release/README.md`](release/README.md) |
| [`tools-gmod-driver`](tools-gmod-driver) | Helps Windows find the G-MOD |

**Build from source** with ESP-IDF v5.3.2:
```
git clone --branch v2.0.15 https://github.com/espressif/esp32-camera firmware/camera/components/esp32-camera
cd firmware/glyph  && idf.py build
cd firmware/camera && idf.py build
```

## FirmGen
We used FirmGen by CraftifAI for firmware work. We gave it fact sheets of our two boards: [`firmgen/inputs`](firmgen/inputs).

**What FirmGen did in our session** (full text: [`firmgen/session_summary.md`](firmgen/session_summary.md)):
1. Opened our gripper_hub project and read the USB servo command code
2. Found the Glyph ESP32-S3 on COM42
3. Looked into why `STATUS` commands showed no received bytes
4. Showed that USB works with a direct serial write at 115200 baud, DTR and RTS off
5. Rebuilt and flashed the original firmware again and repeated the test: 8 bytes received, one `STATUS` command answered
6. Removed the test code and updated the project overview

FirmGen did not move the servo in this session.

## Build it yourself
1. **Print** all parts from `cad/stl` in PLA, in the numbers shown above.
2. **Solder the board:** headers first, then C1 and C2 (long leg in the square pad), then the Glyph on the front and the camera on the back.
3. **Check before power:** with a multimeter, +5V and GND at J1 must not be joined. Then check + and - of the adapter.
4. **Flash the Glyph:** JP1 open, adapter on, USB-C into the Glyph, run `release/1_glyph/FLASH_GLYPH.bat`.
5. **Flash the camera:** adapter off, bridge JP2, adapter on, G-MOD on J5, run `release/2_camera/FLASH_CAMERA.bat`. Then take JP2 off and switch the adapter off and on.
6. **Set the servo ends** in the Glyph's USB console: find them slowly with `pos 1100`, `pos 1200` and so on, then save with `set open <us>` and `set closed <us>`.
7. **Build the claw:** horn and horn plate on the spiral disc, servo on the lid, move the servo to open, push on the disc, then close the lid on the palm with the three fingers in place.
8. **Mount the camera:** light ring and board on the camera frame, frame on the board arm, arm on the lid.
9. **To run without a laptop:** USB-C out, JP1 closed, JP2 open, adapter on.

## How to use it
| Button on the Glyph | What it does |
|---|---|
| **SW6** | Learn the empty view. Press it once after every power-on, with nothing between the fingers |
| **Hold SW4 for 1.5 s** | Teach: this is the object I want |
| **SW4** | Look, and grab it only if it is the taught object |
| **SW5** | Open the fingers |

The Glyph's screen is off by default to save power. The status light shows the state: green is ready, blue is busy, red is an error. Type `screen on` in the USB console to turn the screen on.

**Safety in the firmware:** the servo stays between 1000 and 2000 us and moves about 2 degrees per step, the light ring is limited to 30 %, and no new grip starts when the chip is too hot. Opening always works.

## What we tested
**On the real device:** the Glyph starts, finds the camera and shows READY. It also receives and answers USB commands. We are still testing the full run: look, decide and grab.

**On a PC,** with simulated pictures and temperatures:
- **Shape recognition:** the taught wire cutter scores 86 to 96 out of 100 at every angle, pliers 57 or less, other shapes 5 or less
- **Heat model:** 12 of 12 simulated runs pass
- **Camera link and measuring:** all tests pass

## Limitations
- The recognition numbers above come from simulated pictures. They still have to be measured with the real camera.
- It recognises objects by their outline. Two things with the same outline look the same to it.
- It remembers up to 4 objects and sees one object at a time, from one side.
- The empty view has to be learned again after every power-on, and when the light or the place changes.
- It does not feel how hard it holds. The grip comes from the measured width.
- The fingers are plain PLA, so very soft fruit can bruise.
- The board has no reverse-polarity protection.

## What comes next
- Measure recognition with the real camera on many objects
- Soft finger pads and grip-force sensing
- See more than one side before deciding
- Read printed dates, and check fruit for ripeness and rot
- Simple mounts for shelves, belts, benches and poles

## Team
**Projects by Laksh, Team 73**, Hardware Hackathon 4.0, Coimbatore.

Thank you to PCBCupid, CraftifAI and the mentors.
