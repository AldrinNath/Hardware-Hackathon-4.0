%% build_mg995_model.m
% Builds mg995_torque_ground.slx: Simscape model of the gripper board
% (battery, battery shunt, servo shunt, servo cable), the modified MG995
% (H-bridge driven directly from the ESP32-C3, motor + gearbox, gripper
% contact), the two current-sense chains and the firmware torque loop.
here = fileparts(mfilename('fullpath'));
addpath(here); cd(here);
mg995_params;
mdl = 'mg995_torque_ground';
if bdIsLoaded(mdl), close_system(mdl,0); end
if exist(fullfile(here,[mdl '.slx']),'file'), delete(fullfile(here,[mdl '.slx'])); end
new_system(mdl); load_system('fl_lib'); load_system('nesl_utility');

L.RES  = 'fl_lib/Electrical/Electrical Elements/Resistor';
L.IND  = 'fl_lib/Electrical/Electrical Elements/Inductor';
L.CAP  = 'fl_lib/Electrical/Electrical Elements/Capacitor';
L.SW   = 'fl_lib/Electrical/Electrical Elements/Switch';
L.DIO  = 'fl_lib/Electrical/Electrical Elements/Diode';
L.EREF = 'fl_lib/Electrical/Electrical Elements/Electrical Reference';
L.DCV  = 'fl_lib/Electrical/Electrical Sources/DC Voltage Source';
L.CCS  = 'fl_lib/Electrical/Electrical Sources/Controlled Current Source';
L.VS   = 'fl_lib/Electrical/Electrical Sensors/Voltage Sensor';
L.CS   = 'fl_lib/Electrical/Electrical Sensors/Current Sensor';
L.INER = 'fl_lib/Mechanical/Rotational Elements/Inertia';
L.HS   = 'fl_lib/Mechanical/Rotational Elements/Rotational Hard Stop';
L.MREF = 'fl_lib/Mechanical/Rotational Elements/Mechanical Rotational Reference';
L.TS   = 'fl_lib/Mechanical/Mechanical Sensors/Ideal Torque Sensor';
L.MS   = 'fl_lib/Mechanical/Mechanical Sensors/Ideal Rotational Motion Sensor';
L.S2PS = sprintf('nesl_utility/Simulink-PS\nConverter');
L.PS2S = sprintf('nesl_utility/PS-Simulink\nConverter');
L.SOLV = sprintf('nesl_utility/Solver\nConfiguration');
L.SCMP = sprintf('nesl_utility/Simscape\nComponent');

ab = @(lib,name,pos,varargin) add_block(lib,[mdl '/' name],'Position',pos,varargin{:});
box = @(x,y,w,h) [x y x+w y+h];

%% ---------------- Power stage (Simscape) ----------------
ab(L.DCV,'Battery',box(40,140,40,40),'v0','P.Vbat','Orientation','down');
ab(L.RES,'R_int',box(110,80,40,20),'R','P.Rint');
ab(L.CAP,'C1 (10u)',box(230,140,40,40),'c','P.C1','r','P.C1_esr','Orientation','down');
ab(L.CCS,'MCU+LDO load',box(300,140,40,40),'Orientation','down');
ab(L.CCS,'J2-J3 servos',box(370,140,40,40),'Orientation','down');
ab(L.RES,'R14-R18 (0.2 ohm)',box(110,300,40,20),'R','P.Rbsh');
ab(L.EREF,'BAT_GND ref',box(50,360,30,30));
ab(L.SOLV,'Solver',box(-60,360,50,30));
ab(L.IND,'Cable +',box(470,80,40,20),'l','P.Lc','r','P.Rc');
ab(L.IND,'Cable -',box(470,420,40,20),'l','P.Lc','r','P.Rc');
ab(L.RES,'R3-R7 (0.2 ohm)',box(370,420,40,20),'R','P.Rs');
ab(L.CAP,'C servo',box(570,200,40,40),'c','P.Csv','r','P.Csv_esr','Orientation','down');
legs = {'H1',box(700,120,40,40);'L1',box(700,300,40,40);'H2',box(940,120,40,40);'L2',box(940,300,40,40)};
for k=1:4
    nm = legs{k,1}; pos = legs{k,2}; ron = 'P.Ron_H'; if nm(1)=='L', ron='P.Ron_L'; end
    ab(L.SW,['Q' nm],pos,'R_closed',ron,'G_open','P.Goff','Threshold','0.5','Orientation','down');
    ab(L.DIO,['D' nm],pos+[60 0 60 0],'Vf','P.Vf','Ron','P.Rd','Goff','P.Goff','Orientation','up');
end
ab(L.CS,'I motor',box(790,220,40,30));
hm = ab(L.SCMP,'MG995 motor+gearbox',box(860,215,60,60));
simscape.setBlockComponent(hm,'servo_out_motor');
pv = {'Ra','P.Ra','La','P.La','Ke','P.Ke','eta','P.eta','Tc','P.Tc','bv','P.bv','w_eps','P.w_eps','P0','P.P0'};
for k=1:2:numel(pv), set_param(hm,pv{k},pv{k+1}); end

% sensors
ab(L.VS,'V SERVO_SENSE-GND',box(300,480,40,40));
ab(L.VS,'V SVN-GND',box(560,480,40,40));
ab(L.VS,'V GND-BAT_GND',box(160,480,40,40));
ab(L.VS,'V VBAT-BAT_GND',box(20,480,40,40));

%% ---------------- Mechanics ----------------
ab(L.INER,'J output',box(1060,160,40,40),'inertia','P.J');
ab(L.TS,'Grip torque sensor',box(1060,240,40,40));
ab(L.HS,'Object contact',box(1140,240,40,40),'upper_bnd','P.theta_c','lower_bnd','P.theta_open', ...
   'stiff_up','P.k_obj','stiff_low','P.k_obj','D_up','P.c_obj','D_low','P.c_obj');
ab(L.MS,'Shaft motion',box(1060,330,40,40));
ab(L.MREF,'Frame',box(1140,420,30,30));

%% ---------------- Physical connections ----------------
ph = @(b) get_param([mdl '/' b],'PortHandles');
P_ = @(b,s,i) pick(ph(b),s,i);
% motor ports: find which right port is the physical-signal output Tq
mp = ph('MG995 motor+gearbox');
tmp = add_block(L.PS2S,[mdl '/tmpps']); tp = get_param(tmp,'PortHandles');
iTq = 0;
for k=1:numel(mp.RConn)
    try, l = add_line(mdl,mp.RConn(k),tp.LConn(1)); delete_line(l); iTq = k; break; catch, end
end
delete_block(tmp);
rm = setdiff(1:numel(mp.RConn),iTq);   % [R C]
mR = mp.RConn(rm(1)); mC = mp.RConn(rm(2)); mTq = mp.RConn(iTq);

nodes = {
 'BATP',  {P_('Battery','L',1), P_('R_int','L',1)}
 'BG',    {P_('Battery','R',1), P_('R14-R18 (0.2 ohm)','L',1), P_('BAT_GND ref','L',1), P_('Solver','R',1), ...
           P_('V GND-BAT_GND','R',2), P_('V VBAT-BAT_GND','R',2)}
 'VBAT',  {P_('R_int','R',1), P_('C1 (10u)','L',1), P_('MCU+LDO load','R',2), P_('J2-J3 servos','R',2), ...
           P_('Cable +','L',1), P_('V VBAT-BAT_GND','L',1)}
 'GND',   {P_('R14-R18 (0.2 ohm)','R',1), P_('C1 (10u)','R',1), P_('MCU+LDO load','L',1), P_('J2-J3 servos','L',1), ...
           P_('R3-R7 (0.2 ohm)','L',1), P_('V SERVO_SENSE-GND','R',2), P_('V SVN-GND','R',2), P_('V GND-BAT_GND','L',1)}
 'SS',    {P_('R3-R7 (0.2 ohm)','R',1), P_('Cable -','L',1), P_('V SERVO_SENSE-GND','L',1)}
 'SVN',   {P_('Cable -','R',1), P_('C servo','R',1), P_('QL1','R',2), P_('QL2','R',2), P_('DL1','L',1), P_('DL2','L',1), P_('V SVN-GND','L',1)}
 'SVP',   {P_('Cable +','R',1), P_('C servo','L',1), P_('QH1','L',1), P_('QH2','L',1), P_('DH1','R',1), P_('DH2','R',1)}
 'A',     {P_('QH1','R',2), P_('QL1','L',1), P_('DH1','L',1), P_('DL1','R',1), P_('I motor','L',1)}
 'B',     {P_('QH2','R',2), P_('QL2','L',1), P_('DH2','L',1), P_('DL2','R',1), mp.LConn(2)}
 'Mp',    {P_('I motor','R',2), mp.LConn(1)}
 'SHAFT', {mR, P_('J output','L',1), P_('Grip torque sensor','L',1), P_('Shaft motion','L',1)}
 'CONT',  {P_('Grip torque sensor','R',1), P_('Object contact','L',1)}
 'FRAME', {mC, P_('Object contact','R',1), P_('Shaft motion','R',1), P_('Frame','L',1)}
};
for n = 1:size(nodes,1)
    h = nodes{n,2};
    for k = 2:numel(h), add_line(mdl, h{k-1}, h{k}, 'autorouting','smart'); end
end

%% ---------------- PS <-> Simulink ----------------
% current-source inputs
ab(L.S2PS,'S2PS mcu',box(300,30,30,20),'Unit','A');
ab(L.S2PS,'S2PS aux',box(370,30,30,20),'Unit','A');
add_line(mdl, P_('S2PS mcu','R',1), P_('MCU+LDO load','R',1));
add_line(mdl, P_('S2PS aux','R',1), P_('J2-J3 servos','R',1));
add_block('simulink/Sources/Constant',[mdl '/I_mcu'],'Position',box(240,25,40,30),'Value','P.I_mcu');
add_line(mdl,'I_mcu/1','S2PS mcu/1');

% gate inputs of the four switches, through the driver model
for k=1:4
    nm = legs{k,1};
    s2 = ['S2PS ' nm];
    ab(L.S2PS,s2,legs{k,2}+[-90 -60 -110 -80],'Unit','1','FilteringAndDerivatives','filter', ...
       'SimscapeFilterOrder','1','InputFilterTimeConstant','P.tau_drv');
    add_line(mdl, P_(s2,'R',1), P_(['Q' nm],'R',1),'autorouting','smart');
end

% measurement outputs
meas = {'V SERVO_SENSE-GND','R',1,'V_SS';'V SVN-GND','R',1,'V_SVN';'V GND-BAT_GND','R',1,'V_GND'; ...
        'V VBAT-BAT_GND','R',1,'V_BAT';'I motor','R',1,'I_m';'Grip torque sensor','R',2,'T_grip'; ...
        'Shaft motion','R',2,'W';'Shaft motion','R',3,'TH'};
for k=1:size(meas,1)
    pos = get_param([mdl '/' meas{k,1}],'Position');
    ab(L.PS2S,['PS ' meas{k,4}],[pos(1)+10 pos(4)+30 pos(1)+40 pos(4)+50]);
    add_line(mdl, P_(meas{k,1},meas{k,2},meas{k,3}), P_(['PS ' meas{k,4}],'L',1),'autorouting','smart');
end
ab(L.PS2S,'PS T_del',box(960,240,30,20));
add_line(mdl, mTq, P_('PS T_del','L',1),'autorouting','smart');

%% ---------------- Simulink: command, PWM, drivers ----------------
sl = @(lib,name,pos,varargin) add_block(['simulink/' lib],[mdl '/' name],'Position',pos,varargin{:});
X0 = -900; Y0 = 650;
sl('Sources/Clock','Clock',box(X0,Y0,30,30));
sl('Lookup Tables/1-D Lookup Table','T_cmd profile',box(X0+80,Y0,60,40),'Table','P.Tcmd_v', ...
   'BreakpointsForDimension1','P.Tcmd_t','InterpMethod','Flat','ExtrapMethod','Clip');
sl('Lookup Tables/1-D Lookup Table','I_aux profile',box(X0+80,Y0-90,60,40),'Table','[0 P.I_aux 0]', ...
   'BreakpointsForDimension1','[0 P.t_aux]','InterpMethod','Flat','ExtrapMethod','Clip');
add_line(mdl,'Clock/1','T_cmd profile/1'); add_line(mdl,'Clock/1','I_aux profile/1');
add_line(mdl,'I_aux profile/1','S2PS aux/1','autorouting','smart');

% sense chain A (as drawn): (V_SS+V_GND) wrt BAT_GND -> R9/R10 -> TL072 buffer -> ADC (wrt GND)
YA = Y0+150;
sl('Math Operations/Sum','A in',box(X0+200,YA,25,25),'Inputs','++');
sl('Math Operations/Gain','R9-R10 divider',box(X0+250,YA,50,25),'Gain','P.G_A*P.R10/(P.R9+P.R10)');
sl('Continuous/Transfer Fcn','TL072 GBW',box(X0+330,YA,80,30),'Numerator','1','Denominator','[P.G_A/(2*pi*P.GBW_A) 1]');
sl('Discontinuities/Rate Limiter','TL072 slew',box(X0+440,YA,40,30),'RisingSlewLimit','P.SR_A','FallingSlewLimit','-P.SR_A');
sl('Discontinuities/Saturation','TL072 swing',box(X0+510,YA,40,30),'UpperLimit','P.Vbat-P.VOH_A','LowerLimit','P.VOL_A');
sl('Math Operations/Sum','ADC A ref GND',box(X0+580,YA,25,25),'Inputs','+-');
sl('Discontinuities/Saturation','ADC A range',box(X0+630,YA,40,30),'UpperLimit','P.adc_max','LowerLimit','0');
sl('Continuous/Integrator','int A',box(X0+700,YA,30,30));
add_line(mdl,'PS V_SS/1','A in/1','autorouting','smart'); add_line(mdl,'PS V_GND/1','A in/2','autorouting','smart');
add_line(mdl,'A in/1','R9-R10 divider/1'); add_line(mdl,'R9-R10 divider/1','TL072 GBW/1');
add_line(mdl,'TL072 GBW/1','TL072 slew/1'); add_line(mdl,'TL072 slew/1','TL072 swing/1');
add_line(mdl,'TL072 swing/1','ADC A ref GND/1'); add_line(mdl,'PS V_GND/1','ADC A ref GND/2','autorouting','smart');
add_line(mdl,'ADC A ref GND/1','ADC A range/1'); add_line(mdl,'ADC A range/1','int A/1');

% sense chain B (proposed): V_SS wrt GND -> RRIO amp gain G_B on 3V3 -> ADC
YB = Y0+230;
sl('Math Operations/Gain','G_B',box(X0+250,YB,50,25),'Gain','P.G_B');
sl('Continuous/Transfer Fcn','RRIO GBW',box(X0+330,YB,80,30),'Numerator','1','Denominator','[P.G_B/(2*pi*P.GBW_B) 1]');
sl('Discontinuities/Rate Limiter','RRIO slew',box(X0+440,YB,40,30),'RisingSlewLimit','P.SR_B','FallingSlewLimit','-P.SR_B');
sl('Discontinuities/Saturation','RRIO swing',box(X0+510,YB,40,30),'UpperLimit','P.VOH_B','LowerLimit','P.VOL_B');
sl('Discontinuities/Saturation','ADC B range',box(X0+630,YB,40,30),'UpperLimit','P.adc_max','LowerLimit','0');
sl('Continuous/Integrator','int B',box(X0+700,YB,30,30));
add_line(mdl,'PS V_SS/1','G_B/1','autorouting','smart'); add_line(mdl,'G_B/1','RRIO GBW/1');
add_line(mdl,'RRIO GBW/1','RRIO slew/1'); add_line(mdl,'RRIO slew/1','RRIO swing/1');
add_line(mdl,'RRIO swing/1','ADC B range/1'); add_line(mdl,'ADC B range/1','int B/1');

% firmware (discrete, Ts)
YF = Y0;
sl('Continuous/Transfer Fcn','POS speed filter',box(X0+700,YF+200,80,30),'Numerator','1','Denominator','[1e-3 1]');
add_line(mdl,'PS W/1','POS speed filter/1','autorouting','smart');
zoh = {'Tcmd','T_cmd profile';'intA','int A';'intB','int B';'tz','Clock';'wz','POS speed filter'};
for k=1:5
    sl('Discrete/Zero-Order Hold',['ZOH ' zoh{k,1}],box(X0+780,YF+40*(k-1),30,25),'SampleTime','P.Ts');
    add_line(mdl,[zoh{k,2} '/1'],['ZOH ' zoh{k,1} '/1'],'autorouting','smart');
end
fw = sl('User-Defined Functions/MATLAB Function','Firmware torque loop',box(X0+860,YF,140,150));
fwcode = sprintf(['function [dA, dB, m, i_est] = fw(Tcmd, intA, intB, t, w, P)\n' ...
'%% ESP32-C3 torque loop: ADC averaged over each control period, PI on current.\n' ...
'persistent lastA lastB off ncal integ mprev\n' ...
'if isempty(lastA), lastA=0; lastB=0; off=0; ncal=0; integ=0; mprev=0; end\n' ...
'avgA = (intA-lastA)/P.Ts; avgB = (intB-lastB)/P.Ts; lastA=intA; lastB=intB;\n' ...
'if P.use_fixed > 0.5\n  avg = avgB; G = P.G_B;\nelse\n  avg = avgA; G = P.G_A*P.R10/(P.R9+P.R10);\nend\n' ...
'i_est = 0;\n' ...
'if t < P.t_cal\n' ...
'  if t > 2*P.Ts, off = (off*ncal + avg)/(ncal+1); ncal = ncal+1; end\n' ...
'  m = 0; integ = 0;\n' ...
'else\n' ...
'  iabs = max(avg-off,0)/(G*P.Rs);          %% average shunt current\n' ...
'  i_est = sign(mprev)*iabs/max(abs(mprev),0.05); %% shunt only carries current during ON\n' ...
'  iref = Tcmd/P.Kt_fw;\n' ...
'  if iref > 0, iref = min(iref, max(P.Kw*(P.w_lim - w), 0)); else, iref = max(iref, min(P.Kw*(-P.w_lim - w), 0)); end\n' ...
'  e = iref - i_est;\n' ...
'  integ = min(max(integ + P.Ki*P.Ts*e, -P.dmax), P.dmax);\n' ...
'  m = min(max(P.Kp*e + integ, -P.dmax), P.dmax);\n' ...
'end\n' ...
'mprev = m;\n' ...
'if P.mode < 1.5\n' ...
'  if m >= 0, dA = m; dB = -1; else, dA = -1; dB = -m; end\n' ...
'else\n' ...
'  dA = (1+m)/2; dB = (1-m)/2;\n' ...
'end\n']);
rt = sfroot; ch = rt.find('-isa','Stateflow.EMChart','Path',[mdl '/Firmware torque loop']);
ch.Script = fwcode;
dP = ch.find('-isa','Stateflow.Data','Name','P'); dP.Scope = 'Parameter';
for k=1:5, add_line(mdl,['ZOH ' zoh{k,1} '/1'],['Firmware torque loop/' num2str(k)]); end

% PWM: centre-aligned carrier, compare with dead-time-shifted thresholds
YP = Y0+300;
sl('Sources/Repeating Sequence','Carrier A',box(X0+860,YP,40,30),'rep_seq_t','[0 P.Tpwm/2 P.Tpwm]','rep_seq_y','[0 1 0]');
sl('Math Operations/Bias','Carrier B = 1-c',box(X0+930,YP+50,40,25),'Bias','1');
sl('Math Operations/Gain','neg',box(X0+880,YP+50,30,25),'Gain','-1');
add_line(mdl,'Carrier A/1','neg/1'); add_line(mdl,'neg/1','Carrier B = 1-c/1');
sl('Math Operations/Bias','dA-dt',box(X0+1040,YF,30,20),'Bias','-2*P.t_dead*P.fpwm');
sl('Math Operations/Bias','dA+dt',box(X0+1040,YF+30,30,20),'Bias','2*P.t_dead*P.fpwm');
sl('Math Operations/Bias','dB-dt',box(X0+1040,YF+60,30,20),'Bias','-2*P.t_dead*P.fpwm');
sl('Math Operations/Bias','dB+dt',box(X0+1040,YF+90,30,20),'Bias','2*P.t_dead*P.fpwm');
add_line(mdl,'Firmware torque loop/1','dA-dt/1'); add_line(mdl,'Firmware torque loop/1','dA+dt/1');
add_line(mdl,'Firmware torque loop/2','dB-dt/1'); add_line(mdl,'Firmware torque loop/2','dB+dt/1');
sl('Continuous/Transfer Fcn','SVN seen by driver',box(X0+1180,YP-60,80,30),'Numerator','1','Denominator','[P.tau_in 1]');
add_line(mdl,'PS V_SVN/1','SVN seen by driver/1','autorouting','smart');
cmp = {'H1','<','Carrier A','dA-dt';'L1','>','Carrier A','dA+dt';'H2','<','Carrier B = 1-c','dB-dt';'L2','>','Carrier B = 1-c','dB+dt'};
for k=1:4
    g = ['g' cmp{k,1}];
    sl('Logic and Bit Operations/Relational Operator',['cmp ' g],box(X0+1080,YP+60*(k-1),30,30),'Operator',cmp{k,2}, ...
       'ZeroCross','on');
    sl('Signal Attributes/Data Type Conversion',g,box(X0+1125,YP+60*(k-1),35,25),'OutDataTypeStr','double');
    add_line(mdl,[cmp{k,3} '/1'],['cmp ' g '/1'],'autorouting','smart');
    add_line(mdl,[cmp{k,4} '/1'],['cmp ' g '/2'],'autorouting','smart');
    add_line(mdl,['cmp ' g '/1'],[g '/1']);
    % pin voltage (wrt GND) minus servo ground offset = driver input
    sl('Math Operations/Gain',['pin ' cmp{k,1}],box(X0+1180,YP+60*(k-1),30,25),'Gain','P.V_io');
    sl('Math Operations/Sum',['vin ' cmp{k,1}],box(X0+1240,YP+60*(k-1),25,25),'Inputs','+-');
    sl('Discontinuities/Relay',['driver ' cmp{k,1}],box(X0+1300,YP+60*(k-1),35,30), ...
       'OnSwitchValue','P.Vth+P.Vhys/2','OffSwitchValue','P.Vth-P.Vhys/2','OnOutputValue','1','OffOutputValue','0');
    add_line(mdl,[g '/1'],['pin ' cmp{k,1} '/1']);
    add_line(mdl,['pin ' cmp{k,1} '/1'],['vin ' cmp{k,1} '/1']);
    add_line(mdl,'SVN seen by driver/1',['vin ' cmp{k,1} '/2'],'autorouting','smart');
    add_line(mdl,['vin ' cmp{k,1} '/1'],['driver ' cmp{k,1} '/1']);
    add_line(mdl,['driver ' cmp{k,1} '/1'],['S2PS ' cmp{k,1} '/1'],'autorouting','smart');
end

% battery divider R20/R19 into ADC (wrt GND)
sl('Math Operations/Sum','VBAT wrt GND',box(X0+200,Y0+330,25,25),'Inputs','+-');
sl('Math Operations/Gain','R20-R19 divider',box(X0+250,Y0+330,50,25),'Gain','P.R19/(P.R19+P.R20)');
add_line(mdl,'PS V_BAT/1','VBAT wrt GND/1','autorouting','smart'); add_line(mdl,'PS V_GND/1','VBAT wrt GND/2','autorouting','smart');
add_line(mdl,'VBAT wrt GND/1','R20-R19 divider/1');

%% ---------------- Logging ----------------
logsig = {'Clock/1','T_cmd profile/1','PS T_del/1','PS T_grip/1','PS TH/1','PS W/1','PS I_m/1', ...
          'PS V_SS/1','PS V_SVN/1','PS V_GND/1','PS V_BAT/1','vin L1/1','vin H1/1', ...
          'ADC A range/1','ADC B range/1','Firmware torque loop/3','Firmware torque loop/4', ...
          'R9-R10 divider/1','R20-R19 divider/1','gL1/1','gH1/1','I_aux profile/1','vin L2/1','TL072 swing/1'};
sl('Signal Routing/Mux','log mux',box(X0+1450,Y0,10,400),'Inputs',num2str(numel(logsig)));
for k=1:numel(logsig), add_line(mdl,logsig{k},['log mux/' num2str(k)],'autorouting','smart'); end
sl('Sinks/To Workspace','simlog',box(X0+1500,Y0+185,60,30),'VariableName','logdata','SaveFormat','Array', ...
   'SampleTime','P.Tlog','MaxDataPoints','inf');
add_line(mdl,'log mux/1','simlog/1');

%% ---------------- Model settings ----------------
set_param(mdl,'StopTime','P.Tstop','Solver','ode23t','MaxStep','P.max_step','RelTol','1e-3', ...
    'SolverMode','SingleTasking','ReturnWorkspaceOutputs','on','ZeroCrossAlgorithm','Adaptive');
set_param(mdl,'PreLoadFcn','addpath(fileparts(which(''mg995_torque_ground'')));');
set_param(mdl,'InitFcn','if ~exist(''P'',''var''), mg995_params; end');
annot = Simulink.Annotation([mdl '/MG995 torque control + low-side ground study']);
annot.Position = [40 -60 700 -20];
annot.Text = sprintf(['MG995 torque gripper. BAT_GND = battery minus = 0 V.  GND = board/MCU ground (R14-R18 above BAT_GND).\n' ...
  'SERVO_SENSE = J8-2 (R3-R7 above GND).  SVN = ground inside the servo (after cable).  Parameters: mg995_params.m']);
save_system(mdl, fullfile(here,[mdl '.slx']));
fprintf('Built %s (motor Tq port index %d)\n', mdl, iTq);

function h = pick(p,s,i)
if s=='L', h = p.LConn(i); else, h = p.RConn(i); end
end
