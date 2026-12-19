# Adaptive 2/3-Finger Rack-and-Pinion End-Effector

**Team Vicharaka · Hardware Hackathon 2026**
**Theme:** Adaptive Robotic End-Effector Mechanisms for Industrial Automation

A single gripper that switches between a **2-finger parallel grip** (long and rectangular parts), a **3-finger grip** (round and cylindrical parts) and a **"pointer" mode** (pressing buttons, triggering alarms, starting processes, typing on a keyboard). It switches with servo-driven reconfiguration instead of a tool change.

---

## 1. Problem Statement

Industrial robot arms usually need a special end-effector for each material, shape, weight and surface finish they handle. A gripper built for one job makes the cell less flexible. Every change in production then means new tooling, more cost and downtime for the changeover.

The challenge is to build a **modular or adaptive end-effector** that can handle many kinds of industrial objects without major mechanical changes. It must:

- cope with different object **shapes, sizes, weights, stiffness and surface textures**
- grip **reliably** with **controlled gripping force**
- **confirm** that an object was released
- work in different factory settings: **material handling, machine tending, sorting, assembly and packaging**

### Our approach

In a workshop or factory, most parts fall into two shape families:

| Object family | Examples | Best grip |
|---|---|---|
| **Round / cylindrical** | pipes, bottles, bearings, knobs, round stock | **3-finger** (self-centring, 3-point contact) |
| **Rectangular / long** | bars, boxes, PCBs, extrusions, tools | **2-finger parallel** (flat-face contact) |

Robot cells also do **humanoid-style tasks** that need no grip at all: pressing a start button, acknowledging an alarm, or typing on an HMI or keyboard.

Our end-effector covers all three cases with one mechanism:

1. **Pinion 1 → two racks → symmetric parallel gripper.**
   One pinion drives two opposing racks. The two main fingers therefore always close symmetrically about the centre line. This gives a self-centring 2-finger parallel grip.

2. **Pinion 2 → third rack (perpendicular).**
   A second pinion drives a third rack at right angles to the first pair. It moves the **third finger** in and out, turning the gripper into a **3-finger** grip for round objects.

3. **Third-finger flip servo.**
   A servo mounted on the third finger can rotate it:
   - **out of the way**, so the 2-finger grip can take **large objects** without the third finger interfering
   - into a **horizontal "pointer" position**, where the gripper acts as a single rigid probe to **press buttons, trigger alarms, start processes or type on a keyboard**

| Mode | Pinion 1 (fingers 1 & 2) | Pinion 2 (finger 3) | Flip servo | Use case |
|---|---|---|---|---|
| **2-finger parallel** | active | retracted | finger 3 stowed | boxes, bars, flat parts |
| **3-finger** | active | active | finger 3 vertical | cylinders, round parts |
| **Large object** | fully open → close | retracted | finger 3 flipped clear | oversized parts |
| **Pointer / press** | closed | extended | finger 3 horizontal | buttons, alarms, keyboards |

#### The four modes (CAD renders)

| 2-finger parallel | 3-finger |
|---|---|
| ![2-finger parallel mode](media/mode_2finger.png) | ![3-finger mode](media/mode_3finger.png) |
| Finger 3 retracted and flipped down; fingers 1 & 2 clamp a rectangular block. | Pinion 1 closes fingers 1 & 2 while pinion 2 drives finger 3 in, for a 3-point grip on a cylinder. |
| **Large object** | **Pointer / press** |
| ![Large-object mode](media/mode_large.png) | ![Pointer mode](media/mode_pointer.png) |
| Fingers 1 & 2 at full opening; finger 3 flipped clear, so the part can sit where it would be. | Finger 3 flipped horizontal and pushed out by its rack to press a button. |

Finger colours: **red** = finger 1 (long rack), **purple** = finger 2 (short rack), **green** = finger 3, **blue** = perpendicular rack, **brass** = pinions.

---

## 2. Target Users

- **Small and medium manufacturers** that run high-mix, low-volume production and cannot afford a separate gripper and tool changer for every part.
- **Machine-tending cells** (CNC, injection moulding, 3D-print farms) that must load parts of different shapes *and* press cycle-start or door buttons.
- **Sorting and packaging lines** that handle a mix of round and boxy items.
- **Assembly stations**, where one arm picks parts and also works panels and HMIs.
- **Labs, makerspaces and educators** who need a low-cost, reconfigurable gripper for research and teaching.

---

## 3. Build Instructions

![Assembled prototype, labelled](media/prototype_annotated.jpg)

*The assembled prototype: parallel gripper with its rack, third claw with its rack and flip servo (servo 3), drive servos 1 and 2, the ESP32-CAM on top, and the electronics (custom PCB and battery pack).*

### 3.1 How it was made

| Part group | Process | Material |
|---|---|---|
| Main frame, side plates, servo brackets | Laser cut | Acrylic sheet |
| Sliding supports: guide rails and sliders | Laser cut | Acrylic sheet |
| Racks (2 × parallel, 1 × perpendicular) and fingers | Laser cut | Acrylic sheet |
| Pinion gears | 3D printed | PLA |
| Fasteners | Purchased | M4 bolts and nuts |

### 3.2 Assembly steps

1. **Laser-cut the acrylic parts:** the frame, the side and top plates, the guide rails, the sliders, the racks and the servo brackets. The CAD for these parts is in the Fusion 360 assembly (Section 6).
2. **Glue up the frame and the sliding supports.** Most of the frame and the guide/slider supports are acrylic plates glued together. Glue the guide rails into the frame so the sliders run between them without binding.
3. **Glue each rack to its slider.** Each rack and its slider are glued together into one moving part: one for each parallel finger, and one for the perpendicular (third-claw) rack.
4. **3D-print the two pinion gears** and fit each one onto the output horn of its MG995 servo.
5. **Mount the servos on the laser-cut brackets with M4 bolts and nuts.** Servo 1 drives pinion 1, which runs the two parallel-finger racks. Servo 2 drives pinion 2, which runs the third-claw rack. Servo 3 sits on the end of the third-claw rack and flips the third finger.
6. **Mesh the pinions with the racks.** Check that both parallel fingers move symmetrically and that the third-claw rack slides freely along its whole travel.
7. **Fit the electronics:** the custom PCB (ESP32-C3), the battery pack, and the ESP32-CAM on top of the frame. Wire them as in Section 4.3.

![Top-down view of the prototype](media/prototype_topdown.jpg)

*Top-down view: the gripper frame with the ESP32-CAM, the perpendicular third-claw rack running down the middle, the battery pack and the custom PCB.*

![Fusion 360 assembly](media/fusion_assembly.png)

*The Fusion 360 assembly (`final assem`) the parts were cut from.*

> **Note:** the springs we were supplied had the wrong dimensions, and the 3D printing was delayed. We therefore had to cut the curved top gripping surfaces off the fingers in the CAD model, so the built prototype does not have them.

---

## 4. Wiring & Bill of Materials

### 4.1 Mechanical BOM

| # | Part | Qty | Material / Source | Notes |
|---|---|---|---|---|
| 1 | Main frame / side plates (rack side plates, servo plates, top plates) | — | Acrylic sheet, laser cut | Plates glued together |
| 2 | Pinion gears (servo-mounted) | 2 | PLA, 3D printed | Mounted on the MG995 horns; _module, tooth count_ |
| 3 | Racks: 2 × parallel, 1 × perpendicular | 3 | Acrylic sheet, laser cut | Each glued to its slider; _length, module_ |
| 4 | Fingers (×2 parallel + ×1 third finger) | 3 | Acrylic sheet, laser cut | Curved gripping tips left out (see note in Section 3) |
| 5 | Guide rails and sliders | — | Acrylic sheet, laser cut | Glued into the frame |
| 5a | Servo brackets | 3 | Acrylic sheet, laser cut | Servos fixed with M4 bolts and nuts |
| 6 | McMaster-Carr 2664N577 | — | Purchased | _describe part_ |
| 7 | McMaster-Carr 2006N173 | — | Purchased | _describe part_ |
| 8 | M4 bolt, 10 mm | 12 | Purchased | ₹120 |
| 9 | M4 hex nut, SS304 | 12 | Purchased | ₹72 |

### 4.2 Electronics BOM

| # | Part | Qty | Role in the gripper | Cost (₹) |
|---|---|---|---|---|
| 1 | Tower Pro MG995 high-torque digital servo | 3 | Pinion 1 (parallel fingers), pinion 2 (third-finger rack), third-finger flip | 1,497 |
| 2 | GLYPH C3 (ESP32-C3 dev board, no headers) | 1 | Main controller | 499 |
| 3 | ESP32S-CAM + RHYX-M21-45 camera module | 1 | Vision: object detection / grip and release check | 999 |
| 4 | TB6612FNG dual motor driver (no headers) | 1 | _fill in role_ | 199 |
| 5 | TL072 dual op-amp | 1 | Signal conditioning (e.g. servo current sense for grip-force control) | 49 |
| 6 | Limit switch | 4 | Finger end-stops / object-contact and release verification | 116 |
| 7 | 18650 Li-ion cell | 2 | Battery pack | 298 |
| 8 | TP5100 Li-ion charging module | 1 | Battery charging | 199 |
| 9 | AMS1117 voltage regulator | 1 | 3.3 V logic rail | 29 |
| 10 | 10 µF SMD capacitor (pack of 5) | 1 | Regulator decoupling | 21 |
| 11 | Resistor box | 1 | Sense resistors, dividers, pull-ups | 99 |
| 12 | Male header pins | 2 | Board connections | 48 |
| | | | **Electronics subtotal** | **4,053** |
| | | | Event delivery (2 orders × ₹99) | 198 |

> Mechanical fasteners: ₹192 · **Total purchased: ₹4,443** (excluding 3D-print and acrylic credits)

### 4.3 Wiring

| Signal | ESP32-C3 pin | Device |
|---|---|---|
| PWM: parallel-finger servo | _fill in_ | MG995 #1 signal |
| PWM: third-finger rack servo | _fill in_ | MG995 #2 signal |
| PWM: flip servo | _fill in_ | MG995 #3 signal |
| Grip-force sense (TL072 output) | _fill in (ADC pin)_ | Current-sense amplifier |
| Limit switches ×4 | _fill in_ | End-stops / contact detection |
| UART / Wi-Fi link | _fill in_ | ESP32-CAM |
| Servo power | — | Battery pack → servos (**not** through the AMS1117 or the board's 5 V pin) |
| GND | GND | **Common ground** for battery, servos, ESP32-C3, ESP32-CAM |

_Wiring diagram / schematic: see the PCB link in Section 6._

---

## 5. Current Limitations

- **Prototype materials:** the frame, racks and fingers are glued laser-cut acrylic and the pinions are PLA. Glued joints and printed teeth wear and creep under sustained load and in warm environments. A production version would use bolted or machined parts and metal or nylon gears.
- **No curved gripping tips:** the curved gripping surfaces in the CAD were left off the built prototype (wrong-size springs and delayed 3D printing), so the fingers grip with their flat acrylic edges.
- **Payload:** limited by MG995 torque and PLA gear-tooth strength. Not yet characterised. _Add measured max payload here._
- **Force control:** _describe current state (open-loop servo position / current sensing / FSR)._
- **Release verification:** _describe current state._
- **Rack backlash:** printed rack-and-pinion has play, which limits fine positioning precision.
- **Pointer mode:** suits buttons and keys sized for human fingers. It cannot apply a calibrated press force.
- **Parallel-finger coupling:** both main fingers are driven by one pinion, so they always move symmetrically. Off-centre objects are centred, not gripped in place.
- **No quick-change robot flange** standard has been implemented yet.
- **Environment:** not sealed against dust, coolant or oil.

---

## 6. CAD & PCB Links

| Item | Link |
|---|---|
| Fusion 360 assembly (`final assem`) | _paste Fusion share link_ (screenshot: [media/fusion_assembly.png](media/fusion_assembly.png)) |
| STEP export (`final_assembly.step`) | _repo path or link_ |
| Individual parts (STL / STEP) | _repo folder link_ |
| EasyEDA project | _paste link_ |
| CircuitSpell public project | _paste link_ |

---

## 7. Photos & Demo Video

| | |
|---|---|
| CAD render: isometric | ![CAD iso](media/cad_iso.png) |
| CAD render: gear train (servo side) | ![CAD gear train](media/cad_bottom.png) |
| Physical prototype (labelled) | ![Prototype](media/prototype_annotated.jpg) |
| Physical prototype (top-down) | ![Prototype top-down](media/prototype_topdown.jpg) |
| Fusion 360 assembly | ![Fusion assembly](media/fusion_assembly.png) |
| CAD render: 2-finger mode | ![2-finger CAD](media/mode_2finger.png) |
| CAD render: 3-finger mode | ![3-finger CAD](media/mode_3finger.png) |
| CAD render: large-object mode | ![Large-object CAD](media/mode_large.png) |
| CAD render: pointer mode | ![Pointer CAD](media/mode_pointer.png) |
| 2-finger grip demo | `![2-finger](media/2finger.jpg)` |
| 3-finger grip demo | `![3-finger](media/3finger.jpg)` |
| Pointer / button-press demo | `![Pointer](media/pointer.jpg)` |

**Demo video:** _paste YouTube / Drive link_

---

## 8. FirmGen Task List Screenshots

FirmGen's generated firmware plan and iteration history:

| Stage | Screenshot |
|---|---|
| Initial generated plan | `![FirmGen plan](media/firmgen_plan.png)` |
| Iteration 1 | `![FirmGen iter 1](media/firmgen_iter1.png)` |
| Iteration 2 | `![FirmGen iter 2](media/firmgen_iter2.png)` |
| Final task list | `![FirmGen final](media/firmgen_final.png)` |

---

## Team

_Names and roles._

## License

<<<<<<< HEAD
_e.g. MIT / CC-BY-SA 4.0_
=======
### Team

<table>
  <tr>
    <td align="center" colspan="2"><img src="Project%20photos/Team.jpeg" width="70%" alt="Team 69 (BTP)"/><br/><sub><b>Team 69 (BTP): Nirmal U S, K Nandan, Aldrin Nath</b></sub></td>
  </tr>
</table>

### Prototype

<table>
  <tr>
    <td align="center" width="50%"><img src="Project%20photos/Labelled1.jpeg" width="100%" alt="Side view (labelled)"/><br/><sub><b>Side view (labelled)</b></sub></td>
    <td align="center" width="50%"><img src="Project%20photos/Labelled2.jpeg" width="100%" alt="Top view (labelled)"/><br/><sub><b>Top view (labelled)</b></sub></td>
  </tr>
</table>

### CAD design

<table>
  <tr>
    <td align="center" width="50%"><img src="Project%20photos/CAD1.jpeg" width="100%" alt="CAD assembly: view 1"/><br/><sub><b>CAD assembly: view 1</b></sub></td>
    <td align="center" width="50%"><img src="Project%20photos/CAD2.jpeg" width="100%" alt="CAD assembly: view 2"/><br/><sub><b>CAD assembly: view 2</b></sub></td>
  </tr>
</table>

### Fabrication

<table>
  <tr>
    <td align="center" width="50%"><img src="Project%20photos/3D_printing.jpeg" width="100%" alt="3D printing the gears and joints"/><br/><sub><b>3D printing the gears and joints</b></sub></td>
    <td align="center" width="50%"><img src="Project%20photos/Battery.jpeg" width="100%" alt="2S Li-ion pack with charger board"/><br/><sub><b>2S Li-ion pack with charger board</b></sub></td>
  </tr>
</table>

### Electronics

<table>
  <tr>
    <td align="center" colspan="2"><img src="Project%20photos/Kicad_image.png" width="85%" alt="Custom PCB: KiCad layout (left) and 3D view (right)"/><br/><sub><b>Custom PCB: KiCad layout (left) and 3D view (right)</b></sub></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="Documents/PCBCUPID_GLYPHC3_DEVKIT_Pinout_PNG.avif" width="70%" alt="PCBCupid Glyph-C3 (ESP32-C3) pinout"/><br/><sub><b>PCBCupid Glyph-C3 (ESP32-C3) pinout</b></sub></td>
  </tr>
</table>

### Firmware

<table>
  <tr>
    <td align="center" colspan="2"><img src="Firmgen/Firmgen-Camera_firmware/Screenshot%202026-12-19%20113145.png" width="50%" alt="ESP32-CAM firmware requirements tracked in FirmGen"/><br/><sub><b>ESP32-CAM firmware requirements tracked in FirmGen</b></sub></td>
  </tr>
</table>

### Simulation

<table>
  <tr>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig1_torque_control.png" width="100%" alt="Fig 1: Closed-loop torque control"/><br/><sub><b>Fig 1: Closed-loop torque control</b></sub></td>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig2_ground_nodes_cycle.png" width="100%" alt="Fig 2: Ground-node voltages over a grip cycle"/><br/><sub><b>Fig 2: Ground-node voltages over a grip cycle</b></sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig3_ground_edges_detail.png" width="100%" alt="Fig 3: Switching-edge detail"/><br/><sub><b>Fig 3: Switching-edge detail</b></sub></td>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig4_bipolar_negative_ground.png" width="100%" alt="Fig 4: Bipolar PWM and negative ground excursions"/><br/><sub><b>Fig 4: Bipolar PWM and negative ground excursions</b></sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig5_sense_chain.png" width="100%" alt="Fig 5: Current-sense chain"/><br/><sub><b>Fig 5: Current-sense chain</b></sub></td>
    <td align="center" width="50%"><img src="Simulations/MG995_Gripper_Sim/figs/fig6_static_torque.png" width="100%" alt="Fig 6: MG995 torque vs current and speed"/><br/><sub><b>Fig 6: MG995 torque vs current and speed</b></sub></td>
  </tr>
</table>
>>>>>>> 5bdca4614c7570a5f4e6f1d9ce5198414257b219
