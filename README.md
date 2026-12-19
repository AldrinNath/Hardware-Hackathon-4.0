# Hybrid Adaptive End-Effector

**Hardware Hackathon 4.0 · Team 69 (BTP)**

A robotic gripper that **adapts its grip to the object**. A parallel jaw handles boxes and other flat-sided parts. A third claw moves in for round objects. An ESP32-CAM identifies the object's shape, the jaw grips with a **controlled force**, and limit switches confirm when the object has been grasped and when it has been released.

<p align="center">
  <img src="Project%20photos/Labelled1.jpeg" width="49%" alt="Labelled prototype, side view"/>
  <img src="Project%20photos/Labelled2.jpeg" width="49%" alt="Labelled prototype, top view"/>
</p>

---

## Problem statement

> **Adaptive Robotic End-Effector Mechanisms for Industrial Automation**: develop a modular or adaptive end effector that can handle industrial objects of different shape, size, weight, rigidity and surface texture without extensive mechanical reconfiguration. It must grip reliably, control the gripping force and verify that the object was released.

## How it works

1. **See:** the ESP32-CAM on the frame looks at the object and runs a shape-detection algorithm that classifies it as **rectangular** or **circular**.
2. **Configure:** the gripper sets itself up for that shape.

   | Object | Parallel jaw | Third claw |
   |---|---|---|
   | Rectangular (boxes, blocks) | Grips the two flat faces | Moved out of the way |
   | Circular / spherical | Grips the sides | Moved in as a third contact point, so the object can't roll out |

3. **Grip:** the jaw closes under **closed-loop current control**. Motor current is proportional to torque, so controlling the current sets the gripping force. Fragile objects get a light grip; heavy ones get a firm grip.
4. **Verify:** limit switches confirm contact. After release, the switches must open and the motor current must drop back to its no-load value before the next pick starts.

## Mechanism

The gripper is built around **two perpendicular rack-and-pinion mechanisms**:

- **Parallel gripper rack:** a servo-driven pinion moves the two parallel jaws along one axis.
- **Third-claw rack:** a second rack, perpendicular to the first, moves the third claw into or out of the grasp.
- **Servo 3** at the third claw sets its orientation, so it can fold out of the way or present its face to the object.

The frame is laser-cut acrylic with tab-and-slot joints. The gears and joints are 3D-printed. The servos are MG995.

**CAD files:**
- [Full assembly: `CAD Design/final assem 001.STEP`](CAD%20Design/final%20assem%20001.STEP)
- [Third-claw joint: `CAD Design/middlefingerjoint.step`](CAD%20Design/middlefingerjoint.step)

<p align="center">
  <img src="Project%20photos/CAD1.jpeg" width="45%" alt="CAD render 1"/>
  <img src="Project%20photos/CAD2.jpeg" width="45%" alt="CAD render 2"/>
</p>

## Electronics

A custom 2-layer PCB built around the **PCBCupid Glyph-C3** (ESP32-C3), powered by a **2S Li-ion pack** with an on-pack charger.

- **Servo outputs:** `SERVO1` is a 7-pin header for the current-controlled jaw servo (H-bridge PWM lines, current sense, potentiometer feedback). `SERVO2` and `SERVO3` are standard 3-pin servo headers.
- **Jaw current sense:** a 0.2 Ω shunt (5 × 1 Ω in parallel) and a TL072 amplifier, read by the ESP32-C3's ADC on GPIO3.
- **Limit switches:** inputs on GPIO5, GPIO4 and GPIO20 (internal pull-ups, LOW = contact), with a fourth on GPIO0.
- **Design files:** [KiCad project](PCB%20Design/) · [Gerbers](PCB%20Design/Gerber/) · [`team69_PCB.zip`](PCB%20Design/team69_PCB.zip)

<p align="center"><img src="Project%20photos/Kicad_image.png" width="60%" alt="PCB layout"/></p>

## Simulation

[`Simulations/MG995_Gripper_Sim`](Simulations/MG995_Gripper_Sim/) is a MATLAB Simulink/Simscape model of the MG995 servo, its H-bridge, the board's ground paths and the current-sense chain, running a PI torque loop.
- It predicts about **0.39 N·m of holding torque per amp** of motor current, and a stall torque of about **0.96 N·m** at 7.4 V.
- With a rail-to-rail current-sense amplifier, the commanded grip torque is tracked to within a few percent.
- Run `run_all.m` to reproduce the figures.

## Repository layout

| Folder | Contents |
|---|---|
| [`CAD Design/`](CAD%20Design/) | STEP files of the gripper |
| [`PCB Design/`](PCB%20Design/) | KiCad schematic and layout, Gerbers |
| [`Firmware test/`](Firmware%20test/) | Arduino sketches: camera firmware and shape detection (`Camera firmware/`), limit switches, Glyph-C3 and ESP32-CAM self-tests, the C3 → CAM UART bridge used for flashing |
| [`Firmgen/`](Firmgen/) | ESP-IDF versions of the camera firmware and a Wi-Fi AP test |
| [`Simulations/`](Simulations/) | Simscape model of the servo torque control |
| [`Documents/`](Documents/) | Datasheets and schematics for the ESP32-CAM and Glyph-C3 |
| [`Project photos/`](Project%20photos/) | Renders, prototype and build photos |

## Quick start

1. **Flash the camera:**
   - Upload `Firmware test/C3_UART_Bridge` to the Glyph-C3 so it acts as a USB-serial adapter.
   - Wire C3 GPIO21 → CAM U0R, GPIO20 → U0T, plus 5V and GND. Jumper the CAM's IO0 to GND.
   - Flash `ESP32_CAM_AP` with the command in `Firmware test/Camera firmware/command.txt`.
2. **Connect:** join the `ESP32-CAM` Wi-Fi network. The live stream is at `http://192.168.4.1:81/stream`.
3. **Run shape detection:**
   ```bash
   cd "Firmware test/Camera firmware/ESP32_CAM_Simple"
   pip install opencv-python numpy
   python shape_classifier.py
   ```

## Status

- [x] Mechanism designed, laser-cut and 3D-printed
- [x] Custom PCB fabricated and battery pack built
- [x] Camera streaming and shape detection (rectangular / circular)
- [x] Limit-switch input
- [x] Torque-control simulation
- [ ] Current-controlled jaw firmware on the Glyph-C3
- [ ] Full integration: shape → grip mode → force-controlled pick and verified release

## Team

| Name | Role |
|---|---|
| _Name_ | _Role_ |
| _Name_ | _Role_ |
| _Name_ | _Role_ |
| _Name_ | _Role_ |
