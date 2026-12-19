# Hybrid Adaptive End-Effector

**Hardware Hackathon 4.0 · Team btp**

A modular robotic gripper that combines a **parallel jaw** with a **folding third finger**. A camera picks the grip mode, the jaw grips with a controlled force, and limit switches confirm when an object has been grasped and when it has been released.

<p align="center">
  <img src="Images/CAD1.jpeg" width="48%" alt="CAD render, top view"/>
  <img src="Images/CAD2.jpeg" width="48%" alt="CAD render, isometric view"/>
</p>

---

## Table of contents

1. [Problem statement](#problem-statement)
2. [Our solution](#our-solution)
3. [System architecture](#system-architecture)
4. [Mechanical design](#mechanical-design)
5. [Sensing and control](#sensing-and-control)
6. [Electronics and PCB](#electronics-and-pcb)
7. [Software and firmware](#software-and-firmware)
8. [Repository layout](#repository-layout)
9. [Getting started](#getting-started)
10. [Project status and roadmap](#project-status-and-roadmap)
11. [Team](#team)

---

## Problem statement

> **Adaptive Robotic End-Effector Mechanisms for Industrial Automation**
>
> Industrial robot arms usually need a dedicated end effector for each material, shape, weight and surface finish. Single-purpose grippers make a robot cell less flexible, and every change of product brings extra cost and downtime.
>
> The task is to build a modular or adaptive end effector that can handle a wide range of industrial objects without much mechanical reconfiguration. It has to cope with different shapes, sizes, weights, stiffness and surface textures. It also has to grip reliably, control its gripping force and verify that the object was released. It should work in different factory settings and support material handling, machine tending, sorting, assembly and packaging.

| Requirement | How we address it |
|---|---|
| Different **shapes and sizes** | Hybrid design: the parallel jaw handles prismatic parts, and the third finger folds in for round parts. The jaw stroke is set by a rack and pinion. |
| **No extensive reconfiguration** | The grip mode is chosen in software from the camera view, so nothing has to be swapped by hand. |
| Different **weights and rigidity** | Closed-loop **current (torque) control** on the jaw actuator sets the gripping force, so fragile items get a gentle grip and heavy items a firm one. |
| **Reliable gripping** | Contact is confirmed with limit switches on the jaws and the finger. Three-point contact is used for spheres. |
| **Release verification** | The limit switches must open, and the motor current must fall back to its no-load value, before the next pick starts. |
| **Adaptable across factories** | The gripper is self-contained: battery-powered, on-board MCU, Wi-Fi camera. It has a simple mounting frame and needs only power and a command link from the arm. |

---

## Our solution

The gripper has two mechanisms in one frame.

1. **Parallel jaw:** two opposing fingers on linear slides, driven symmetrically by a single servo through a **rack-and-pinion** pair. Both jaws close on the centre line, so the object stays centred whatever its width.
2. **Folding finger:** a servo-driven finger mounted beside the jaw. It can **fold out of the way** or **swing in** to form a third contact point.

### Grip modes

| Detected object | Finger | Parallel jaw | Notes |
|---|---|---|---|
| **Rectangular / prismatic** (boxes, blocks, PCBs) | Folded **out** | Grips the two flat faces | Two-face clamp gives the most contact area |
| **Circular / spherical** (balls, cans seen end-on, round parts) | Folded **in** | Grips the sides | Three contact points stop the object rolling out of a two-point grip |
| **Unknown** | Folded **in** (default) | Low-force grip | Conservative fallback, then re-classify |

### Operating sequence

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Detect: pick request
    Detect --> Configure: shape = RECT / CIRCLE
    Detect --> Detect: UNKNOWN (retry)
    Configure --> Approach: finger in/out, jaw opened
    Approach --> Grip: arm in position
    Grip --> Hold: limit switches closed AND current at setpoint
    Grip --> Fault: timeout / no contact
    Hold --> Release: place request
    Release --> Verify
    Verify --> Idle: switches open AND current back to no-load
    Verify --> Fault: object still detected
    Fault --> Idle: operator reset
```

---

## System architecture

```mermaid
flowchart LR
    subgraph Gripper
        CAM["ESP32-CAM<br/>(AI-Thinker, OV3660)<br/>Wi-Fi AP + MJPEG stream"]
        MCU["Glyph-C3<br/>(ESP32-C3)<br/>gripper controller"]
        JAW["Parallel-jaw actuator<br/>(current-controlled servo)"]
        FIN["Finger servos<br/>SERVO1 / SERVO2"]
        LS["4x limit switches"]
        CS["Shunt + op-amp<br/>current sense"]
        BAT["2S Li-ion pack<br/>+ 2S charger"]
    end
    PC["Host PC<br/>Python + OpenCV<br/>shape classifier"]

    CAM -- "MJPEG :81/stream (Wi-Fi)" --> PC
    PC -- "grip mode" --> MCU
    MCU -- "PWM (H-bridge)" --> JAW
    JAW --> CS -- "ADC (GPIO3)" --> MCU
    MCU -- "servo PWM" --> FIN
    LS -- "GPIO" --> MCU
    BAT --> MCU & JAW & FIN & CAM
```

* The **ESP32-CAM** runs as a stand-alone Wi-Fi access point and streams MJPEG video.
* A **host PC** joins that network, reads the stream and classifies the object (see [Vision](#vision-shape-detection)).
* The **Glyph-C3** (ESP32-C3) on the custom PCB runs the actuators, reads the limit switches and closes the current loop for the jaw.

---

## Mechanical design

* **Frame:** flat plates with interlocking **tab-and-slot** joints, as visible in the renders. The joints locate the parts without extra fasteners and keep the frame stiff and easy to assemble.
* **Parallel jaw:** a central spur gear (pinion) on the jaw servo drives **two racks** in opposite directions. Each rack carries one jaw on a slide, so both jaws move symmetrically.
* **Fingers:** slotted finger plates with a row of mounting holes. Finger pads (for example, soft or high-friction inserts) can be bolted on at different positions to suit an object without redesigning the gripper.
* **Folding finger:** a separate servo-driven link that folds the third finger into or out of the grasp.
* **Manufacturing:** parts are 3D-printed (FDM, Bambu Lab).

<p align="center"><img src="Images/3D_printing.jpeg" width="60%" alt="Gripper parts being 3D printed"/></p>

The full assembly is in [`CAD Design/final assem 001.STEP`](CAD%20Design/) and opens in any CAD package (SolidWorks, Fusion 360, FreeCAD, Onshape).

---

## Sensing and control

### Vision (shape detection)

Shape detection runs on the **host PC**, using the camera's MJPEG stream. This keeps the ESP32-CAM free for streaming and lets us use full OpenCV and neural-network tools.

Two classifiers are provided in `Arduino test/Camera firmware/ESP32_CAM_Simple/`:

| Script | Method |
|---|---|
| `shape_classifier.py` | Classical OpenCV. Candidate objects come from k-means colour segmentation (several cluster counts) and, optionally, Canny edges. The best candidate is scored on three geometric features. |
| `shape_sam.py` | Segments the frame with **FastSAM** (`FastSAM-s.pt`), then scores each mask with the same geometric features. Click an object to lock onto it. |

**Geometric features** (these hold up for tilted rectangles and for circles seen at an angle):

| Feature | Definition | Rectangle | Circle | Weight |
|---|---|---|---|---|
| `fill` | object area ÷ area of its minimum rotated bounding box | ≈ 1.0 | ≈ π/4 ≈ 0.785 | 0.50 |
| `ellipse` | object area ÷ area of fitted ellipse | far from 1 | ≈ 1.0 | 0.35 |
| `corners` | vertex count of the simplified contour | 4 | many | 0.15 |

Each feature gives a 0–1 match score for each class, and a class's score is the weighted sum. The winning class must score at least **0.50** and lead the other class by at least **0.15**; otherwise the result is `UNKNOWN`. Scores are smoothed over time (exponential smoothing, α = 0.3) so the decision does not flicker.

### Contact and release detection: limit switches

Four limit switches (J4–J7 on the PCB) sit on the jaws and the finger. Each switch connects a GPIO to GND, so the inputs use the MCU's internal pull-ups and read **LOW = contact**.

* **Grip confirmed:** the switches for the active grip mode are closed.
* **Release verified:** all switches are open again after the jaw opens. Together with the current check below, this gives two independent confirmations that the object has left the gripper.

### Force control: closed-loop current control

For a DC motor, output torque is proportional to armature current:

$$\tau = K_t \, I$$

The jaw is driven through a rack and pinion of pitch radius $r$, so the clamping force is:

$$F \approx \frac{\eta \, N \, K_t \, I}{r}$$

where $N$ is the servo's internal gear ratio and $\eta$ is the drivetrain efficiency. **Regulating the motor current therefore regulates the gripping force.**

Current-sense chain on the PCB:

* **Shunt:** 5 × 1 Ω resistors in parallel (R3–R7), giving **0.2 Ω** in the motor return path (`SERVO_SENSE`).
* **Amplifier:** TL072 (U3A), non-inverting, gain = 1 + 10 kΩ / 10 kΩ = **2**.
* **Overall:** **0.4 V/A**, read on GPIO3 (ADC1) of the ESP32-C3.

Control loop (runs on the Glyph-C3):

```text
I_set  = F_target * r / (eta * N * Kt)      # force -> current setpoint
loop @ ~1 kHz:
    I_meas = adc_mV(GPIO3) / 400             # 0.4 V/A
    e      = I_set - I_meas
    duty   = clamp(Kp*e + Ki*∫e dt, 0, duty_max)
    drive H-bridge (PWMH/PWML) with duty
    if limit switches closed and |e| small for T_settle: state = HOLD
```

During the approach the jaw runs in position mode, using the servo potentiometer on the `POS` line. When the jaw is about to make contact, it switches to current mode, so the final squeeze is set by force, not by position. A fragile object gets a low `F_target`; a heavy one gets a higher setpoint.

> `Kt`, `N`, `η` and the current-to-force mapping still have to be **calibrated** on the actual servo, for example by gripping a load cell or a kitchen scale at several current setpoints.

---

## Electronics and PCB

KiCad project: [`PCB Design/`](PCB%20Design/) (`Effector_PCB.kicad_pro`). Gerbers are in `PCB Design/Gerber/` and as `team69_PCB.zip`.

* **Board:** 2-layer, 1.6 mm FR-4, **80.45 × 79.45 mm**
* **MCU:** [PCBCupid Glyph-C3](https://pcbcupid.com) (ESP32-C3) module (custom symbol and footprint in `Glyph.kicad_sym` and `Glyph.pretty/`)
* **Power:** 2S Li-ion pack (`VBAT`, 6.0–8.4 V), charged by an on-pack 2S lithium charger board. An **AMS1117-3.3** LDO supplies the 3.3 V logic. An **SS34** Schottky diode feeds that rail to the Glyph.
* **Current sensing:** 0.2 Ω shunts for the jaw motor and for the total battery current, with TL072 op-amp stages.
* **Battery monitoring:** resistor divider on `BAT_VOLTAGE` (R20/R19) and amplified battery current on `BAT_OUT`, both brought out to headers.

<p align="center"><img src="Images/Battery.jpeg" width="50%" alt="2S Li-ion pack with charger board"/></p>

### Connectors

| Ref | Name | Pins |
|---|---|---|
| J1 | `Batt_Conn` | VBAT, battery − (through shunt) |
| J2 | `Servo1_Conn` | GND, VBAT, SERVO1 |
| J3 | `Servo2_Conn` | GND, VBAT, SERVO2 |
| J8 | `CC_Servo` (current-controlled jaw) | VBAT, SERVO_SENSE, PWMH1, PWML1, PWMH2, PWML2, POS |
| J4–J7 | `Limit_Switch1–4` | signal, GND |
| J9 | `Batt_Voltage` | BAT_VOLTAGE, GND |
| J10 | `Batt_Current` | BAT_OUT, GND |

### GPIO map (Glyph-C3 / ESP32-C3)

| GPIO | Net | Function |
|---|---|---|
| GPIO6 | `PWMH1` | Jaw H-bridge, high side A |
| GPIO7 | `PWML1` | Jaw H-bridge, low side A |
| GPIO10 | `PWMH2` | Jaw H-bridge, high side B |
| GPIO1 | `PWML2` | Jaw H-bridge, low side B (shared with on-board LED) |
| GPIO3 | `SERVO_OUT` | Jaw motor current (ADC1, 0.4 V/A) |
| GPIO8 | `SERVO1` | Finger servo 1 PWM |
| GPIO9 | `SERVO2` | Finger servo 2 PWM |
| GPIO5 | `LM_SW1` | Limit switch 1 |
| GPIO20 | `LM_SW2` | Limit switch 2 |
| GPIO4 | `LM_SW3` | Limit switch 3 |
| GPIO0 | `LM_SW4` | Limit switch 4 |

> GPIO8 and GPIO9 are ESP32-C3 **strapping pins**. Make sure the servo signal lines are not held LOW while the board boots.

---

## Software and firmware

| Component | Target | Location | Description |
|---|---|---|---|
| **Camera AP firmware** | ESP32-CAM | `Arduino test/Camera firmware/ESP32_CAM_AP/` | Full camera server: WPA2 SoftAP, MJPEG stream, snapshots, JSON control API, settings saved to NVS, OTA, flash-LED control with safety cap and timeout |
| Simple camera firmware | ESP32-CAM | `Arduino test/Camera firmware/ESP32_CAM_Simple/ESP32_CAM_Simple.ino` | Minimal AP camera with resolution menu and OTA |
| **Shape classifier** | Host PC | `Arduino test/Camera firmware/ESP32_CAM_Simple/*.py` | `cam_vision.py` (low-latency MJPEG reader), `shape_classifier.py`, `shape_sam.py` |
| C3 → CAM UART bridge | Glyph-C3 | `Arduino test/C3_UART_Bridge/` | Turns the Glyph-C3 into a USB-serial adapter for flashing and debugging the ESP32-CAM |
| Board self-tests | Glyph-C3 / ESP32-CAM | `Arduino test/Glyph_C3_Test/`, `Arduino test/ESP32_CAM_Test/` | Bring-up tests: chip info, LED, Wi-Fi scan, battery, camera sensor ID, ASCII preview |
| Camera experiments | ESP32-CAM | `Arduino test/ESP32_CAM_OTA_Stream/`, `Arduino test/ESP32_CAM_SD_OTA/` | Station-mode streaming with OTA; SD-card capture and timelapse |
| Layered ESP-IDF camera firmware | ESP32-CAM | `Firmgen-Camera_firmware/cam_control/` | ESP-IDF project with app / services / platform / BSP layers (FirmGen) |
| AP client monitor | Glyph-C3 | `wifi_ap_clients/` | ESP-IDF utility that logs which stations are connected to an AP |

### Camera HTTP API (`ESP32_CAM_AP`)

Default network: SSID **`ESP32-CAM`**, password **`esp32cam123`**, IP **`192.168.4.1`** (change these before deployment).

| Method | Endpoint | Description |
|---|---|---|
| GET | `/` | Offline web UI |
| GET | `:81/stream` | MJPEG stream (browser, VLC, OpenCV) |
| GET | `/capture?size=QXGA&flash=1` | Single JPEG snapshot (works while streaming) |
| GET | `/status` | Settings and system status (JSON) |
| POST | `/control` | Set camera settings, e.g. `{"framesize":"VGA","quality":12,"fps":20}` |
| POST | `/flash` | `{"on":true,"level":40}` |
| POST | `/settings/save` · `/settings/reset` | Save settings to NVS, or erase them |
| POST | `/ota` | Firmware `.bin` as the raw request body |
| POST | `/reboot` | Restart |

---

## Repository layout

```text
Hardware-Hackathon-4.0/
├── CAD Design/
│   └── final assem 001.STEP          # full gripper assembly
├── PCB Design/
│   ├── Effector_PCB.kicad_{pro,sch,pcb}
│   ├── Glyph.kicad_sym, Glyph.pretty/ # Glyph-C3 symbol + footprint
│   ├── Gerber/                        # fabrication outputs
│   └── team69_PCB.zip                 # zipped Gerbers for the fab house
├── Arduino test/
│   ├── Camera firmware/
│   │   ├── ESP32_CAM_AP/              # main camera firmware (+ web_ui.h)
│   │   ├── ESP32_CAM_Simple/          # simple camera firmware + Python vision
│   │   └── command.txt                # esptool flashing command
│   ├── C3_UART_Bridge/                # Glyph-C3 as USB-UART for the CAM
│   ├── Glyph_C3_Test/                 # MCU board self-test
│   ├── ESP32_CAM_Test/                # camera self-test
│   ├── ESP32_CAM_OTA_Stream/
│   └── ESP32_CAM_SD_OTA/
├── Firmgen-Camera_firmware/           # layered ESP-IDF camera firmware
├── wifi_ap_clients/                   # ESP-IDF AP client monitor
└── Images/                            # renders and build photos
```

---

## Getting started

### 1. Flash the ESP32-CAM, using the Glyph-C3 as a USB-UART bridge

1. Upload `Arduino test/C3_UART_Bridge/C3_UART_Bridge.ino` to the Glyph-C3. Use board **ESP32C3 Dev Module** with **USB CDC On Boot: Enabled**.
2. Wire the two boards (crossed):

   | Glyph-C3 | ESP32-CAM |
   |---|---|
   | GPIO21 (TX) | U0R |
   | GPIO20 (RX) | U0T |
   | 5V (USB) | 5V |
   | GND | GND |

3. On the ESP32-CAM, jumper **IO0 → GND** and reset it to enter download mode.
4. In the Arduino IDE, open `ESP32_CAM_AP.ino`. Select **AI Thinker ESP32-CAM** with partition scheme **Minimal SPIFFS (1.9MB APP with OTA)**, then run *Sketch → Export Compiled Binary*.
5. Flash the merged binary through the Glyph's COM port:

   ```bash
   esptool --chip esp32 --port COM5 --baud 115200 --before no-reset --after no-reset \
           --no-stub write-flash -z 0x0 ESP32_CAM_AP.ino.merged.bin
   ```

6. Remove the IO0 jumper and reset. Later updates can go over the air:
   `curl -X POST --data-binary @ESP32_CAM_AP.ino.bin http://192.168.4.1/ota`

### 2. Run the shape classifier

```bash
cd "Arduino test/Camera firmware/ESP32_CAM_Simple"
pip install opencv-python numpy
# connect the PC to the "ESP32-CAM" Wi-Fi network, and close any browser stream tab
python shape_classifier.py                  # live stream from http://192.168.4.1:81/stream
python shape_classifier.py --rotate180      # if the camera is mounted upside down
python shape_classifier.py --image test.jpg # run on a saved photo

# Optional: segmentation-based version
pip install ultralytics torch
python shape_sam.py
```

Keys: `q`/`Esc` quit · `d` toggle debug overlay · `s` save frame.

### 3. Build the PCB

Upload `PCB Design/team69_PCB.zip` to a PCB fab house (2 layers, 1.6 mm). Open the KiCad project to generate the BOM.

---

## Project status and roadmap

- [x] Concept and mechanism selection (hybrid parallel jaw + folding finger)
- [x] CAD assembly
- [x] 3D-printed parts
- [x] Custom PCB designed (KiCad) and Gerbers generated
- [x] 2S battery pack with charger
- [x] ESP32-CAM bring-up, AP streaming firmware with OTA
- [x] Shape classifier (OpenCV + FastSAM variants)
- [ ] Gripper controller firmware on the Glyph-C3: finger servos, limit switches, current-loop jaw control
- [ ] Link from host PC to Glyph-C3 (send grip mode over Wi-Fi)
- [ ] Current-to-force calibration
- [ ] Integrated pick-and-place tests on a range of objects (boxes, balls, fragile items)

---

## Team

**Team btp**: Hardware Hackathon 4.0

| Name | Role |
|---|---|
| _Add name_ | Mechanical design / CAD |
| _Add name_ | Electronics / PCB |
| _Add name_ | Firmware / vision |

---

## License

_Add a license (for example, MIT for software and CERN-OHL-P for hardware)._
