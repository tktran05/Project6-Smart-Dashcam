function R = simulate_detector(D, P, overrides)
% SIMULATE_DETECTOR  Chạy mô hình dashcam_event_detector trên dữ liệu D (từ load_imu_csv).
%   P         – struct thông số (từ dashcam_params, xem params_struct.m)
%   overrides – struct tùy chọn để thay thông số, ví dụ struct('CRASH_DV_KMH', 5)
% Trả về:
%   R.ev_t, R.ev_kind – thời điểm (theo t của file CSV) và loại sự kiện (1 crash, 2 brake)
%   R.t, R.mag, R.dv, R.long_f, R.state – tín hiệu theo từng mẫu

mdl = 'dashcam_event_detector';
if nargin < 3, overrides = struct(); end
load_system(mdl);
in = Simulink.SimulationInput(mdl);
vars = P;
vars.imu_tend = D.tend;
vars.imu_ax = [D.t - D.offset, D.ax];
vars.imu_ay = [D.t - D.offset, D.ay];
vars.imu_az = [D.t - D.offset, D.az];
f = fieldnames(overrides);
for i = 1:numel(f), vars.(f{i}) = overrides.(f{i}); end
f = fieldnames(vars);
for i = 1:numel(f), in = in.setVariable(f{i}, vars.(f{i})); end
out = sim(in);

R.t      = out.tout + D.offset;
R.mag    = out.mag_log(:);
R.dv     = out.dv_log(:);
R.long_f = out.long_log(:);
R.state  = out.state_log(:);
ev       = out.event_log(:);
kind     = out.kind_log(:);
idx      = find(ev > 0.5 & [true; ev(1:end-1) < 0.5]);   % sườn lên của event_out
R.ev_t    = R.t(idx);
R.ev_kind = kind(idx);
end
