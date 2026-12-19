function R = run_scenario(name)
%RUN_SCENARIO  Simulate one case and save results/<name>.mat
%   full_fixed  : whole grip cycle, torque loop uses the proposed sense amp
%   full_asdrawn: whole grip cycle, torque loop uses U3A exactly as drawn
%   det_c1u     : 0.8 N.m hold on the object, 1 uF on the servo PCB (edge detail)
%   det_c47u    : same, 47 uF electrolytic on the servo PCB
%   det_bipolar : same as det_c1u but bipolar (locked anti-phase) PWM
here = fileparts(mfilename('fullpath')); addpath(here); cd(here);
mdl = 'mg995_torque_ground';
if ~exist(fullfile(here,[mdl '.slx']),'file'), build_mg995_model; end
mg995_params;                      % creates P
switch name
    case 'full_fixed'
        P.Tlog = 5e-6;
    case 'full_asdrawn'
        P.Tlog = 5e-6; P.use_fixed = 0;
    otherwise                       % detail runs: fingers already on the object
        P.theta_c = -0.8/P.k_obj; P.t_cal = 5e-4;   % object already squeezed to 0.8 N.m
        P.Tcmd_t = [0 5e-4]; P.Tcmd_v = [0 0.8];
        P.Tstop = 8e-3; P.Tlog = 2e-8; P.max_step = 1e-6;
        P.t_aux = [1 2];            % other servos idle
        switch name
            case 'det_c47u',    P.Csv = 47e-6; P.Csv_esr = 0.3;
            case 'det_bipolar', P.mode = 2;
        end
end
load_system(mdl);
in = Simulink.SimulationInput(mdl);
in = in.setVariable('P',P);
tic; out = sim(in); el = toc;
d = out.logdata;
if startsWith(name,'det'), d = d(d(:,1) >= P.Tstop - 0.4e-3, :); end
cols = {'t','Tcmd','Tdel','Tgrip','th','w','Im','VSS','VSVN','VGND','VBAT','vinL1','vinH1', ...
        'adcA','adcB','m','iest','U3Ain','Vdiv','gL1','gH1','Iaux','vinL2','TLout'};
R = struct('name',name,'P',P,'elapsed',el);
for k=1:numel(cols), R.(cols{k}) = d(:,k); end
if ~exist(fullfile(here,'results'),'dir'), mkdir(fullfile(here,'results')); end
save(fullfile(here,'results',[name '.mat']),'R');
fprintf('%s done in %.0f s, %d samples\n', name, el, size(d,1));
end
