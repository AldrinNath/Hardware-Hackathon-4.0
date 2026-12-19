%% run_all.m  -  rebuild the model, run every case, make the figures (about 6 min)
here = fileparts(mfilename('fullpath')); cd(here); addpath(here);
build_mg995_model;
for n = {'det_c1u','det_c47u','det_bipolar','full_fixed','full_asdrawn'}
    run_scenario(n{1});
end
make_figures;
