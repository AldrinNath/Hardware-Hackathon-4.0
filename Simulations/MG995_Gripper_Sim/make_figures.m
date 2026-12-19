%% make_figures.m  -  plots + summary from results/*.mat
here = fileparts(mfilename('fullpath')); cd(here); addpath(here);
fd = fullfile(here,'figs'); if ~exist(fd,'dir'), mkdir(fd); end
ld = @(n) getfield(load(fullfile(here,'results',[n '.mat'])),'R');
F  = ld('full_fixed'); A = ld('full_asdrawn');
D1 = ld('det_c1u'); D2 = ld('det_c47u'); DB = ld('det_bipolar');
P  = F.P;
fixs = @(R) R.Tgrip * sign(-min(R.Tgrip) < max(R.Tgrip) - 0.5);   % squeeze = positive
sgn = 1; if abs(min(F.Tgrip)) > abs(max(F.Tgrip)), sgn = -1; end
for R = {'F','A','D1','D2','DB'}, eval([R{1} '.Tgrip = sgn*' R{1} '.Tgrip;']); end
c = lines(7); set(groot,'defaultAxesFontSize',10,'defaultLineLineWidth',1.1);
env = @(R,x) deal_env(R.t, x, 1e-4);
txt = {};
say = @(varargin) fprintf([varargin{1} '\n'], varargin{2:end});

%% Fig 1: torque control over a grip cycle (proposed sense amp)
f = figure('Position',[50 50 1100 900],'Color','w');
tl = tiledlayout(4,1,'TileSpacing','compact');
title(tl,'Fig 1  Torque control of the modified MG995, full grip cycle (proposed sense amplifier in the loop)');
nexttile; hold on; grid on
plot(F.t,F.Tcmd,'k--','LineWidth',1.5); plot(F.t,F.Tgrip,'Color',c(1,:)); plot(F.t,movmean(F.Tdel,40),'Color',c(2,:));
plot(F.t,P.Kt_out*F.iest,'Color',c(5,:));
text(0.05,0.12,'approach: speed-limited to 1.5 rad/s','FontSize',8); text(0.455,0.62,{'command lowered: gear friction','keeps the grip (back off to reduce)'},'FontSize',8);
ylabel('Torque (N.m)'); legend('Command','Grip torque on object','Motor torque at shaft','Firmware estimate K_t\times i_{est}','Location','northwest');
yyaxis right; ylim(get(gca,'YLim')); yt = get(gca,'YTick'); set(gca,'YTickLabel',compose('%.0f',yt/P.r_finger)); ylabel(sprintf('Fingertip force (N) at r = %.0f mm',P.r_finger*1e3));
nexttile; hold on; grid on
plot(F.t,rad2deg(F.th),'Color',c(1,:)); yline(rad2deg(P.theta_c),':','object surface');
ylabel('Servo angle (deg)'); yyaxis right; plot(F.t,F.w,'Color',c(2,:)); ylabel('Speed (rad/s)');
nexttile; hold on; grid on
plot(F.t,movmean(F.Im,20),'Color',c(1,:)); plot(F.t,F.iest,'Color',c(5,:)); ylabel('Current (A)');
legend('Motor current (true)','Firmware estimate','Location','northwest');
nexttile; hold on; grid on
plot(F.t,F.m,'Color',c(4,:)); ylabel('Duty m'); xlabel('Time (s)'); ylim([-1 1]);
exportgraphics(f,fullfile(fd,'fig1_torque_control.png'),'Resolution',150); close(f);

%% Fig 2: low-side ground nodes over the grip cycle
f = figure('Position',[50 50 1100 850],'Color','w');
tl = tiledlayout(4,1,'TileSpacing','compact');
title(tl,'Fig 2  Low-side ground nodes over the grip cycle (min/max per 100 \mus window)');
plots = {F.VSS,'SERVO\_SENSE - GND  (R3-R7 drop)';F.VSVN,'Servo ground SVN - GND  (what the gate drivers see)'; ...
         F.VGND,'GND - BAT\_GND  (R14-R18 drop, lifts the MCU)';F.VSVN+F.VGND,'Servo ground SVN - BAT\_GND (total lift)'};
for k=1:4
    nexttile; hold on; grid on
    s5 = F.t > 0.005; [tt,lo,hi,av] = deal_env(F.t(s5),plots{k,1}(s5),1e-4);
    fill([tt; flipud(tt)],[lo; flipud(hi)],c(k,:),'FaceAlpha',0.25,'EdgeColor','none'); plot(tt,av,'Color',c(k,:));
    xr = P.t_aux; patch([xr fliplr(xr)],[min(lo) min(lo) max(hi) max(hi)],[0.8 0.8 0.8],'FaceAlpha',0.2,'EdgeColor','none');
    ylabel('V'); title(plots{k,2},'FontWeight','normal');
end
xlabel('Time (s)  -  grey band: J2/J3 servos drawing 1 A');
exportgraphics(f,fullfile(fd,'fig2_ground_nodes_cycle.png'),'Resolution',150); close(f);

%% Fig 3: switching-edge detail, 1 uF vs 47 uF on the servo board
f = figure('Position',[50 50 1100 900],'Color','w');
tl = tiledlayout(4,2,'TileSpacing','compact');
title(tl,'Fig 3  Ground nodes at 0.8 N.m grip, three PWM periods (left: 1 \muF on servo PCB, right: 47 \muF)');
for col = 1:2
    R = D1; if col==2, R = D2; end
    w = R.t >= R.t(end)-3*P.Tpwm; t = (R.t(w)-R.t(find(w,1)))*1e6;
    nexttile(col); hold on; grid on; plot(t,R.VSS(w),'Color',c(1,:)); plot(t,R.VSVN(w),'Color',c(2,:));
    ylabel('V wrt GND'); legend('SERVO\_SENSE','servo ground SVN','Location','best');
    nexttile(col+2); hold on; grid on; plot(t,R.VGND(w),'Color',c(3,:)); plot(t,R.VSVN(w)+R.VGND(w),'Color',c(4,:));
    ylabel('V wrt BAT\_GND'); legend('GND','SVN','Location','best');
    nexttile(col+4); hold on; grid on; plot(t,R.Im(w),'Color',c(1,:)); plot(t,R.VSS(w)/P.Rs,'Color',c(2,:));
    ylabel('A'); legend('motor current','shunt current','Location','best');
    nexttile(col+6); hold on; grid on; plot(t,R.vinH1(w),'Color',c(1,:)); plot(t,R.vinL1(w),'Color',c(2,:)); plot(t,R.vinL2(w),'Color',c(5,:));
    yline(P.Vth+P.Vhys/2,':'); yline(P.Vth-P.Vhys/2,':'); yline(0,'-k');
    ylabel('Driver input (V)'); xlabel('Time (\mus)'); legend('H1','L1','L2 (held on)','Location','best');
end
exportgraphics(f,fullfile(fd,'fig3_ground_edges_detail.png'),'Resolution',150); close(f);

%% Fig 4: bipolar PWM drives SERVO_SENSE negative
f = figure('Position',[50 50 1100 650],'Color','w');
tl = tiledlayout(3,1,'TileSpacing','compact');
title(tl,'Fig 4  Bipolar (locked anti-phase) PWM at 0.8 N.m: shunt current reverses every period');
w = DB.t >= DB.t(end)-3*P.Tpwm; t = (DB.t(w)-DB.t(find(w,1)))*1e6;
nexttile; hold on; grid on; plot(t,DB.VSS(w)); plot(t,DB.VSVN(w)); yline(0,'k'); ylabel('V wrt GND'); legend('SERVO\_SENSE','SVN');
nexttile; hold on; grid on; plot(t,DB.Im(w)); plot(t,DB.VSS(w)/P.Rs); ylabel('A'); legend('motor','shunt');
nexttile; hold on; grid on; plot(t,DB.vinH1(w)); plot(t,DB.vinL1(w)); yline(0,'k'); ylabel('Driver input (V)'); xlabel('Time (\mus)'); legend('H1','L1');
exportgraphics(f,fullfile(fd,'fig4_bipolar_negative_ground.png'),'Resolution',150); close(f);

%% Fig 5: current sense as drawn vs proposed
f = figure('Position',[50 50 1100 900],'Color','w');
tl = tiledlayout(4,1,'TileSpacing','compact');
title(tl,'Fig 5  U3A as drawn (TL072 on VBAT/BAT\_GND) versus a rail-to-rail amp on 3V3/GND');
nexttile; hold on; grid on
plot(A.t,A.Tcmd,'k--','LineWidth',1.5); plot(A.t,A.Tgrip,'Color',c(2,:)); plot(F.t,F.Tgrip,'Color',c(1,:));
ylabel('Torque (N.m)'); legend('Command','Grip torque, loop on U3A as drawn','Grip torque, loop on proposed amp','Location','northwest');
nexttile; hold on; grid on
[tt,lo,hi] = env(A,A.U3Ain); fill([tt; flipud(tt)],[lo; flipud(hi)],c(1,:),'FaceAlpha',0.3,'EdgeColor','none');
yline(P.Vcm_A,'r--','TL072 input needs > ~3 V above BAT\_GND'); yline(P.VOL_A,'m--','TL072 output floor ~1.5 V');
ylabel('U3A pin 3 (V)'); ylim([0 3.5]);
nexttile; hold on; grid on
[tt,lo,hi,av] = env(A,A.adcA); plot(tt,av,'Color',c(2,:));
[tt,lo,hi,av] = env(F,F.adcB); fill([tt; flipud(tt)],[lo; flipud(hi)],c(1,:),'FaceAlpha',0.25,'EdgeColor','none'); plot(tt,av,'Color',c(1,:));
ylabel('ADC pin (V)'); legend('U3A as drawn (mean)','proposed (min-max)','proposed (mean)','Location','northwest');
nexttile; hold on; grid on
plot(F.t,F.Vdiv); yline(3.3,'r--','ESP32-C3 supply / abs-max 3.6 V'); yline(P.adc_max,'m--','ADC range');
ylabel('BAT\_VOLTAGE (V)'); xlabel('Time (s)'); ylim([0 6]);
exportgraphics(f,fullfile(fd,'fig5_sense_chain.png'),'Resolution',150); close(f);

%% Fig 6: static torque figures from the same motor model
Rsup  = P.Rint + 2*P.Rc + P.Rs + P.Rbsh;        % path shared with the battery while ON
Rbr   = P.Ra + P.Ron_H + P.Ron_L;
d     = P.dmax;
Vb    = [6.0 7.4 8.4];
f = figure('Position',[50 50 1100 800],'Color','w');
tl = tiledlayout(2,2,'TileSpacing','compact');
title(tl,'Fig 6  MG995 torque figures (output shaft) with this board');
nexttile; hold on; grid on
i = linspace(0,2.8,100); T = P.Kt_out*i;
plot(i,T,'Color',c(1,:)); xlabel('Motor current (A)'); ylabel('Holding torque (N.m)');
yyaxis right; plot(i,P.Rs*i,'--','Color',c(2,:)); plot(i,(P.Rs+P.Rbsh)*i + P.I_mcu*P.Rbsh,':','Color',c(3,:));
ylabel('Ground lift during ON (V)'); legend('Torque = \eta K_e i','SERVO\_SENSE - GND','SVN - BAT\_GND (no cable)','Location','northwest');
title(sprintf('K_t at shaft = %.3f N.m/A (%.2f kgf.cm/A)',P.Kt_out,P.Kt_out/0.0980665),'FontWeight','normal');
nexttile; hold on; grid on
for k=1:3
    for withsh = [1 0]
        Rs_ = Rsup - (1-withsh)*(P.Rs+P.Rbsh);
        Ist = d*Vb(k)/(Rbr + d*Rs_);
        wv = linspace(0,(d*Vb(k))/P.Ke,200);
        iv = (d*Vb(k) - P.Ke*wv)/(Rbr + d*Rs_);
        Tv = P.Kt_out*iv - P.Tc*(wv>0);
        ls = '-'; if ~withsh, ls = ':'; end
        plot(wv,max(Tv,0),ls,'Color',c(k,:));
    end
end
xlabel('Output speed (rad/s)'); ylabel('Torque (N.m)');
legend('6.0 V board','6.0 V no shunts','7.4 V board','7.4 V no shunts','8.4 V board','8.4 V no shunts');
nexttile; hold on; grid on
vv = linspace(4.8,8.4,50);
Tb = P.Kt_out*d*vv./(Rbr + d*Rsup); Tn = P.Kt_out*d*vv./(Rbr + d*(Rsup-P.Rs-P.Rbsh));
plot(vv,Tb,'Color',c(1,:)); plot(vv,Tn,':','Color',c(1,:)); xlabel('Battery voltage (V)'); ylabel('Stall torque (N.m)');
title(sprintf('1 N.m = %.0f N at the fingertip (r = %.0f mm)',1/P.r_finger,P.r_finger*1e3),'FontWeight','normal');
legend('with 0.2+0.2 \Omega shunts','without shunts','Location','northwest');
nexttile; axis off
Ist74 = d*7.4/(Rbr+d*Rsup); Ist74n = d*7.4/(Rbr+d*(Rsup-P.Rs-P.Rbsh));
rows = {
 sprintf('Fitted MG995 model (6 V datasheet: 10 kgf.cm, 0.16 s/60 deg, 2.5 A)')
 sprintf('  K_e at shaft = %.3f V.s/rad,  eta = %.2f,  K_t(hold) = %.3f N.m/A', P.Ke, P.eta, P.Kt_out)
 sprintf('  R_a = %.2f ohm,  T_friction = %.3f N.m', P.Ra, P.Tc)
 sprintf('At 7.4 V, duty limit %.2f:', d)
 sprintf('  stall current %.2f A (%.2f A without shunts)', Ist74, Ist74n)
 sprintf('  stall torque %.2f N.m = %.1f kgf.cm (%.2f N.m without shunts)', P.Kt_out*Ist74, P.Kt_out*Ist74/0.0980665, P.Kt_out*Ist74n)
 sprintf('  fingertip force at %.0f mm: %.1f N', P.r_finger*1e3, P.Kt_out*Ist74/P.r_finger)
 sprintf('  SERVO\\_SENSE at stall: %.2f V;  SVN - BAT\\_GND: %.2f V', P.Rs*Ist74, (P.Rs+P.Rbsh)*Ist74+P.Rbsh*P.I_mcu)
 sprintf('  power lost in the two shunts at stall: %.2f W', (P.Rs+P.Rbsh)*Ist74^2)
};
text(0,1,rows,'VerticalAlignment','top','FontName','Consolas','FontSize',9);
exportgraphics(f,fullfile(fd,'fig6_static_torque.png'),'Resolution',150); close(f);

%% Numbers for the write-up
fid = fopen(fullfile(here,'results','summary.txt'),'w');
pr = @(varargin) fprintf(fid,[varargin{1} '\n'],varargin{2:end});
for R = {D1,D2,DB}
    R = R{1}; on = R.gH1 > 0.5 | (R.P.mode==2 & R.gL1 < 0.5);
    pr('== %s (Tcmd 0.8 N.m, Csv %.0f uF, mode %d)', R.name, R.P.Csv*1e6, R.P.mode);
    pr('  motor current mean %.3f A, grip torque %.3f N.m', mean(R.Im), mean(R.Tgrip));
    pr('  SERVO_SENSE-GND: min %.3f  max %.3f  mean %.3f V', min(R.VSS), max(R.VSS), mean(R.VSS));
    pr('  SVN-GND:         min %.3f  max %.3f V', min(R.VSVN), max(R.VSVN));
    pr('  GND-BAT_GND:     min %.3f  max %.3f  mean %.3f V', min(R.VGND), max(R.VGND), mean(R.VGND));
    pr('  SVN-BAT_GND:     min %.3f  max %.3f V', min(R.VSVN+R.VGND), max(R.VSVN+R.VGND));
    pr('  driver input H1: high-level min %.3f V, low-level min %.3f V', min(R.vinH1(R.gH1>0.5)), min(R.vinH1(R.gH1<0.5)));
    pr('  driver input L1: high-level min %.3f V, low-level min %.3f V', min(R.vinL1(R.gL1>0.5)), min(R.vinL1(R.gL1<0.5)));
    pr('  U3A pin3 max %.3f V; TL072 out %.3f..%.3f V; ADC_A %.3f..%.3f; ADC_B %.3f..%.3f', max(R.U3Ain), min(R.TLout), max(R.TLout), min(R.adcA), max(R.adcA), min(R.adcB), max(R.adcB));
    pr('  firmware i_est %.3f A vs true mean %.3f A', mean(R.iest), mean(R.Im));
end
for R = {F,A}
    R = R{1};
    pr('== %s', R.name);
    for tw = [0.24 0.34 0.44 0.51 0.60]
        k = R.t > tw-0.02 & R.t < tw;
        pr('  t=%.2f Tcmd %.2f  grip %.3f  Tdel %.3f  Im %.3f  iest %.3f  m %.2f  VGND %.3f', tw, mean(R.Tcmd(k)), mean(R.Tgrip(k)), mean(R.Tdel(k)), mean(R.Im(k)), mean(R.iest(k)), mean(R.m(k)), mean(R.VGND(k)));
    end
    kk = R.t > 0.02 & R.t < 0.30;
    pr('  impact: peak grip torque %.3f N.m at t=%.3f; contact at t=%.3f', max(R.Tgrip), R.t(find(R.Tgrip==max(R.Tgrip),1)), R.t(find(R.th >= P.theta_c,1)));
    s = R.t > 0.005;
    pr('  (t>5ms) SERVO_SENSE min %.3f max %.3f; SVN-GND min %.3f max %.3f; GND min %.3f max %.3f; Vdiv max %.3f', min(R.VSS(s)), max(R.VSS(s)), min(R.VSVN(s)), max(R.VSVN(s)), min(R.VGND(s)), max(R.VGND(s)), max(R.Vdiv(s)));
    k = R.t > P.t_aux(1)+0.005 & R.t < P.t_aux(2); k0 = R.t > P.t_aux(1)-0.02 & R.t < P.t_aux(1);
    pr('  aux servo step: GND mean %.3f -> %.3f V; grip %.3f -> %.3f', mean(R.VGND(k0)), mean(R.VGND(k)), mean(R.Tgrip(k0)), mean(R.Tgrip(k)));
end
fclose(fid); type(fullfile(here,'results','summary.txt'));

function [tt,lo,hi,av] = deal_env(t,x,dt)
b = floor(t/dt)+1;
lo = accumarray(b,x,[],@min); hi = accumarray(b,x,[],@max); av = accumarray(b,x,[],@mean);
n = accumarray(b,1); keep = n>0; tt = ((find(keep))-0.5)*dt;
lo = lo(keep); hi = hi(keep); av = av(keep);
end
