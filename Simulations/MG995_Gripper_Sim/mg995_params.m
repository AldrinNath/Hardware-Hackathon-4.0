%% mg995_params.m  -  parameters for mg995_torque_ground.slx
% Every number that is a guess is marked (EST). Change them here, then re-run.
% Node names follow the KiCad schematic: VBAT, GND, BAT_GND, SERVO_SENSE (J8-2).
%
% Ground convention used everywhere:
%   BAT_GND = battery negative = 0 V (Simscape electrical reference)
%   GND     = MCU / board ground, joined to BAT_GND through R14..R18 (5 x 1 ohm = 0.2 ohm)
%   SERVO_SENSE = J8 pin 2, joined to GND through R3..R7 (5 x 1 ohm = 0.2 ohm)
%   SVN     = ground inside the servo (source of the low-side FETs), SERVO_SENSE + servo-cable drop

P = struct();

%% Battery and board
P.Vbat    = 7.4;      % V   2S LiPo nominal (EST: change to your pack)
P.Rint    = 0.05;     % ohm pack + wiring resistance (EST)
P.C1      = 10e-6;    % F   C1 at AMS1117 input (VBAT-GND)
P.C1_esr  = 0.01;     % ohm
P.I_mcu   = 0.10;     % A   ESP32-C3 + AMS1117 draw from VBAT (EST, Wi-Fi off)
P.I_aux   = 1.0;      % A   other servos on J2/J3 while they move (EST)
P.t_aux   = [0.40 0.44];  % s   window in which J2/J3 servos draw I_aux

%% Shunts (from schematic)
P.Rs      = 1/5;      % ohm R3..R7, servo low-side shunt
P.Rbsh    = 1/5;      % ohm R14..R18, battery shunt

%% Servo cable (3-wire lead, about 25-30 cm)
P.Lc      = 0.3e-6;   % H   per conductor (EST)
P.Rc      = 0.03;     % ohm per conductor (EST)

%% Inside the modified MG995
P.Csv     = 1e-6;     % F   decoupling cap on the servo PCB (EST: measure it!)
P.Csv_esr = 0.02;     % ohm
P.Ron_H   = 0.08;     % ohm high-side FET on-resistance (EST)
P.Ron_L   = 0.05;     % ohm low-side FET on-resistance (EST)
P.Goff    = 1e-7;     % S   off-state leakage conductance
P.Vf      = 0.8;      % V   body-diode forward drop
P.Rd      = 0.05;     % ohm body-diode on-resistance

%% MG995 motor + gearbox, referred to the output shaft
% Fitted to TowerPro MG995 data at 6 V: 10 kgf.cm stall, 0.16 s/60 deg,
% 2.5 A stall (MG996R sheet), 0.17 A no-load (EST).
V6 = 6; Ist = 2.5; I0 = 0.17; wnl = deg2rad(60)/0.16; Tst = 10*0.0980665;
P.Ra      = V6/Ist - P.Ron_H - P.Ron_L;   % ohm armature (datasheet stall R minus FETs)
P.La      = 0.6e-3;                       % H   armature inductance (EST)
P.Ke      = (V6 - I0*V6/Ist)/wnl;         % V.s/rad back-EMF constant at the output shaft
P.eta     = Tst/(P.Ke*Ist);               % gear efficiency so that 2.5 A gives 10 kgf.cm
P.Tc      = P.eta*P.Ke*I0;                % N.m Coulomb friction (no-load current)
P.bv      = 1e-3;                         % N.m.s/rad viscous friction
P.w_eps   = 0.05;                         % rad/s friction smoothing
P.P0      = 0.005;                        % W    efficiency-switch smoothing
P.Ngear   = 200;                          % gear ratio (EST, only sets inertia)
P.Jm      = 8e-8;                         % kg.m^2 rotor inertia (EST)
P.J       = P.Jm*P.Ngear^2 + 1e-4;        % kg.m^2 inertia at output incl. fingers
P.Kt_out  = P.eta*P.Ke;                   % N.m/A torque per amp at standstill (grip)

%% Gripper and object
P.theta_c   = 0.3;    % rad free travel before fingers touch the object (EST)
P.theta_open= -0.25;  % rad fully-open mechanical stop
P.k_obj     = 32;     % N.m/rad object + finger stiffness at the servo shaft (20 N/mm at 4 cm)
P.c_obj     = 0.3;    % N.m.s/rad contact damping
P.r_finger  = 0.04;   % m   shaft-to-fingertip lever arm (EST: take from your CAD)

%% Gate drive (MCU pin -> driver inside the servo)
P.V_io    = 3.3;      % V   ESP32-C3 GPIO high level
P.Vth     = 1.4;      % V   driver input threshold, referred to servo ground SVN (EST)
P.Vhys    = 0.2;      % V   driver input hysteresis (EST)
P.tau_drv = 50e-9;    % s   driver + FET switching time constant
P.tau_in  = 20e-9;    % s   driver input RC (signal wire + gate input)
P.t_dead  = 0.5e-6;   % s   dead time between H and L of one leg

%% PWM
P.fpwm    = 20e3;     % Hz
P.Tpwm    = 1/P.fpwm;
P.mode    = 1;        % 1 = sign-magnitude, low-side recirculation; 2 = bipolar (locked anti-phase)

%% Firmware current / torque loop
P.Ts      = 2*P.Tpwm; % s   control period (10 kHz)
P.Kt_fw   = P.Kt_out; % N.m/A torque constant the firmware uses
P.Kp      = 0.25;     % duty per A
P.Ki      = 1200;     % duty per A.s
P.dmax    = 0.95;     % duty limit
P.t_cal   = 0.01;     % s   ADC offset calibration with motor off
P.w_lim   = 1.5;      % rad/s approach speed limit (firmware, from POS pot)
P.Kw      = 2;        % A per rad/s speed-limit gain
P.use_fixed = 1;      % 1 = proposed sense amp drives the loop; 0 = U3A as drawn drives it

%% Current-sense chain A: U3A as drawn (TL072 on VBAT/BAT_GND, buffer, R9/R10 divider)
P.R9      = 1e3;      % ohm value not given in the schematic ("R") (EST)
P.R10     = 10e3;
P.G_A     = 1;        % R8 in feedback, no resistor to ground => unity gain
P.GBW_A   = 3e6;      % Hz  TL072
P.SR_A    = 13e6;     % V/s TL072 slew rate
P.VOL_A   = 1.5;      % V   TL072 cannot swing closer than ~1.5 V to its rails
P.VOH_A   = 1.5;
P.Vcm_A   = 3.0;      % V   TL072 inputs need ~3 V above V- (BAT_GND)

%% Current-sense chain B: proposed fix (rail-to-rail op-amp on 3V3/GND, gain 1+10k/3.3k)
P.G_B     = 1 + 10e3/3.3e3;
P.GBW_B   = 10e6;     % Hz  e.g. TLV9062
P.SR_B    = 6.5e6;    % V/s
P.VOL_B   = 0.02;
P.VOH_B   = 3.28;

%% ESP32-C3 ADC
P.adc_max = 2.5;      % V   usable range at 12 dB attenuation
P.R20     = 100e3;    % ohm battery divider top (VBAT side)
P.R19     = 220e3;    % ohm battery divider bottom (GND side)

%% Torque command profile (held flat between breakpoints)
P.Tcmd_t  = [0    0.01 0.25 0.35 0.45 0.52];
P.Tcmd_v  = [0    0.30 0.50 0.80 0.50 -0.30];   % N.m at the servo output shaft

%% Simulation
P.Tstop    = 0.62;
P.max_step = 5e-6;
P.Tlog     = 2e-6;

clear V6 Ist I0 wnl Tst
