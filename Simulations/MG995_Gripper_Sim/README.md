# MG995 torque gripper: Simscape model of the board, the ground nodes and the torque

## Files
| File | What it is |
|---|---|
| `mg995_torque_ground.slx` | The Simulink/Simscape model (open it in MATLAB R2026b) |
| `mg995_params.m` | Every parameter. Guessed values are marked `(EST)` |
| `servo_out_motor.ssc` | Custom Simscape block: MG995 motor + gearbox referred to the output shaft, with gear efficiency |
| `build_mg995_model.m` | Regenerates the `.slx` from scratch |
| `run_scenario.m` | Runs one case and saves it to `results/<case>.mat` |
| `make_figures.m` | Makes `figs/*.png` and `results/summary.txt` |
| `run_all.m` | Runs all of the above (about 6 minutes) |

To simulate it yourself: open MATLAB in this folder, run `mg995_params`, then press Run in the model.
Or type `run_all` to reproduce every figure.

## What the model contains
- **Board:**
  - Battery (7.4 V, 0.05 Ω).
  - R14–R18 (0.2 Ω) between BAT_GND and GND.
  - C1.
  - The MCU/LDO load and the J2/J3 servos as current loads (1 A step at 0.40–0.44 s).
  - R3–R7 (0.2 Ω) between SERVO_SENSE (J8-2) and GND.
- **Servo cable:** 0.3 µH and 30 mΩ per wire.
- **Inside the servo:**
  - Decoupling capacitor.
  - H-bridge of four switches with body diodes.
  - MG995 motor and gearbox.
- **Gate drive:**
  - The ESP32 pin swings 0/3.3 V with respect to GND.
  - The driver inside the servo switches on its input *with respect to the servo's own ground (SVN)*, with a 1.4 V threshold.
  - This is how ground lift reaches the gate drive.
- **Current sense, both versions in parallel:**
  - **A, as drawn:** U3A, a TL072 on VBAT/BAT_GND. Unity gain, with its ~1.5 V output floor, its ~3 V input-range limit and its slew rate.
  - **B, proposed:** a rail-to-rail op-amp on 3V3/GND with gain 4.
- **Firmware:**
  - 20 kHz sign-magnitude PWM with low-side recirculation and 0.5 µs dead time.
  - 10 kHz PI current loop.
  - The ADC reading is averaged over each control period and divided by the duty, because the low-side shunt only carries current while the high-side switch is on.
  - Approach speed is limited to 1.5 rad/s from the POS pot, and the loop runs in torque mode on contact.
- **Gripper:** output inertia, 0.3 rad of free travel, then an object with a stiffness of 32 N·m/rad at the shaft (20 N/mm at 40 mm).

## MG995 torque model (fitted to the 6 V datasheet: 10 kgf·cm, 0.16 s/60°, 2.5 A stall)
- K_e at the shaft = 0.854 V·s/rad, gear efficiency η = 0.46.
- **Holding torque = 0.392 N·m per amp** (4.0 kgf·cm/A).
- At 7.4 V with this board: stall current is 2.44 A and **stall torque is 0.96 N·m (9.7 kgf·cm)**, about 24 N at a 40 mm fingertip.
- Without the two shunts it would be 1.10 N·m, so the 0.4 Ω of shunts costs about 13 % of the stall torque. At stall they dissipate 2.4 W, which is 0.24 W in each 1 Ω resistor.

## Results (figs/)
- **Fig 1 – torque control with the proposed amplifier.**
  - 0.5 N·m command gives 0.50 N·m of grip. 0.8 N·m gives 0.81 N·m.
  - The firmware current estimate is within 2–4 % of the true current.
  - When the command drops from 0.8 to 0.5, the grip stays at 0.79 N·m because the lossy gear train holds it. To lower the grip, back off and squeeze again.
- **Fig 2 – ground nodes over the whole cycle.**
  - GND rises up to 0.55 V above BAT_GND, and the J2/J3 servos alone add 0.2 V.
  - SERVO_SENSE reaches +0.55 V and goes as low as −0.34 V.
  - The servo ground SVN reaches +1.04 V with respect to GND.
- **Fig 3 – switching edges at 0.8 N·m (2.07 A).**
  - With 1 µF on the servo PCB, the cable and capacitor ring at about 100 kHz:
    - SERVO_SENSE swings from −0.19 to +0.59 V, and SVN from −0.55 to +0.98 V with respect to GND.
    - The shunt current goes to −1 A on every edge.
    - The OFF level at the driver input reaches −1.0 V, and the ON level drops to 2.3 V.
  - With 47 µF the ringing is gone, SVN stays between 0.14 and 0.52 V, and the shunt current is smooth.
- **Fig 4 – bipolar (locked anti-phase) PWM.** The shunt current reverses every period:
  - SERVO_SENSE goes to −0.75 V and SVN to −1.5 V.
  - A driver input sees −1.4 V.
  - The H1 ON level dips to 1.9 V, close to the 1.5 V threshold. **Use sign-magnitude PWM.**
- **Fig 5 – U3A as drawn.**
  - Pin 3 never goes above about 1 V, which is below the ~3 V the TL072 inputs need, so the output stays at its 1.5 V floor.
  - The firmware therefore sees no current, the duty sits at 0.95, and the motor runs at stall current whatever torque you command. Grip is about 1.4 N·m, with a 2.1 N·m impact.
  - The BAT_VOLTAGE divider puts 5.0 V on an ESP32 pin, and the abs-max is 3.6 V.
- **Fig 6:** torque against current, torque–speed curves at 6.0, 7.4 and 8.4 V, and stall torque against battery voltage.

## Schematic issues found (as I read the image – please check)
1. **U3A cannot measure the current.** A TL072 on a single VBAT supply needs its inputs about 3 V above BAT_GND and cannot output below about 1.5 V. The signal is only 0–0.6 V.
   - Its output can also rise to VBAT − 1.5 V ≈ 5.9 V, which is too much for the ADC pin.
   - Fix: use a rail-to-rail op-amp powered from 3V3/GND (for example TLV9062 or MCP6002), non-inverting gain ≈ 4 (R8 = 10 k, 3.3 k to GND). Add an RC of about 1 k / 100 nF before the ADC so the firmware can average.
2. **U3A is referenced to BAT_GND** (R10 and V−), but the ADC is referenced to GND. The reading then includes the battery-shunt drop, which every other load changes. Reference the amplifier to GND, and take the GND side of the sense from the R3–R7 pad (a Kelvin connection).
3. **U3B:** R11 seems to go to pin 5, which is the **+** input. That is positive feedback, so the output will latch. It also has the same TL072 range problem.
4. **Battery divider:** 100 k on top and 220 k on the bottom gives 0.69 × VBAT = 5.1 V. Swap the ratio, for example 220 k on top and 68 k on the bottom, which gives 1.98 V at 8.4 V.
5. **Ground nets:** J1 pin 2 is not labelled in the image, and GND only meets BAT_GND through R14–R18. The model assumes BAT_GND is the battery minus terminal. Confirm this is what you intended.
6. **Servo decoupling:** put about 47 µF of low-ESR capacitance plus 100 nF across the bridge inside the servo. This removes the ringing in Fig 3 and keeps the pulsed current off the cable and the shunt.
7. **Shunt size:** each 1 Ω resistor carries 0.24 W at stall, which needs a 1206 part or larger. A single 50 mΩ shunt with gain 16 would cut every ground lift here by 4×.
8. **Dead time:** the ESP32-C3 has no MCPWM peripheral with hardware dead time. Make sure H and L of each leg never overlap. The model uses 0.5 µs.

## Estimated values to replace with measurements
Battery voltage, motor inductance (0.6 mH), gear ratio and rotor inertia, the capacitor on the servo PCB, cable inductance, driver threshold, R9, and the gripper geometry (free travel, object stiffness, 40 mm lever arm). All of them are in `mg995_params.m`.
