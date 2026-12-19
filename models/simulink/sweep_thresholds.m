% SWEEP_THRESHOLDS  Quét ngưỡng trên LOG IMU THẬT có nhãn để chọn ngưỡng cuối.
%   Ngưỡng va chạm CRASH_DV = 4 : 1 : 12 km/h (ΔV trong 150 ms),  thời gian phanh BRAKE_MIN = 100 : 100 : 500 ms
%   Mỗi cặp: số sự kiện, bắt đúng (TP), báo nhầm (FP), recall, precision, F1.
%
%   sweep_thresholds                              % mặc định: ../data/imu_real_labeled.csv
%   APPLY_INI = true; sweep_thresholds            % ghi ngưỡng chọn được vào config/dashcam.ini

if ~exist('csv_file', 'var'), csv_file = fullfile('..', 'data', 'imu_real_labeled.csv'); end
if ~exist('APPLY_INI', 'var'), APPLY_INI = false; end
mdl = 'dashcam_event_detector';
dashcam_params;
params_struct;
if ~exist([mdl '.slx'], 'file'), build_event_detector; end
D = load_imu_csv(csv_file, CALIB_N);
mi = find(D.mark > 0);
if isempty(mi), error('%s không có cột mark (nhãn hành động)', csv_file); end

crash_list = 4:1:12;
brake_list = 100:100:500;
rows = zeros(0, 9);
for cg = crash_list
    for bm = brake_list
        R = simulate_detector(D, P, struct('CRASH_DV_KMH', cg, 'BRAKE_MIN_S', bm / 1000));
        S = score_marks(D.mk_t, D.mk_code, R.ev_t, D.mk_end);
        f1 = 2 * S.precision * S.recall / max(S.precision + S.recall, eps);
        rows(end+1, :) = [cg, bm, numel(R.ev_t), S.tp, S.n_target, S.fp, S.recall, S.precision, f1]; %#ok<SAGROW>
        fprintf('crash dV %.0f km/h, brake %d ms: %d sự kiện, recall %.0f%%, precision %.0f%%\n', ...
            cg, bm, numel(R.ev_t), 100*S.recall, 100*S.precision);
    end
end
T = array2table(rows, 'VariableNames', ...
    {'crash_dv_kmh', 'brake_min_ms', 'events', 'tp', 'targets', 'fp', 'recall', 'precision', 'f1'});
disp(T);
writetable(T, 'sweep_result.csv');

% ---- chọn ngưỡng: F1 cao nhất; nếu nhiều ô bằng nhau thì lấy ô ở GIỮA vùng tốt (an toàn hơn) ----
best = T(T.f1 >= max(T.f1) - 1e-9, :);
cg_mid = median(best.crash_dv_kmh);  bm_mid = median(best.brake_min_ms);
[~, k] = min(abs(best.crash_dv_kmh - cg_mid) / 1.0 + abs(best.brake_min_ms - bm_mid) / 100);
pick = best(k, :);
fprintf('\n=> Đề xuất: crash_dv_kmh = %.0f km/h, brake_min_ms = %d ms  (recall %.0f%%, precision %.0f%%, F1 %.2f)\n', ...
    pick.crash_dv_kmh, pick.brake_min_ms, 100*pick.recall, 100*pick.precision, pick.f1);
fprintf('   Vùng tốt nhất: crash_dv_kmh %.0f–%.0f km/h, brake_min_ms %d–%d ms\n', min(best.crash_dv_kmh), max(best.crash_dv_kmh), ...
    min(best.brake_min_ms), max(best.brake_min_ms));

% ---- bản đồ nhiệt ----
fig = figure('Name', 'Sweep', 'Position', [100 100 1100 400]);
names = {'recall', 'precision', 'f1'};
for i = 1:3
    subplot(1,3,i);
    M = reshape(T.(names{i}), numel(brake_list), numel(crash_list));
    h = heatmap(crash_list, brake_list, round(M, 2));
    h.XLabel = 'CRASH\_DV (km/h)'; h.YLabel = 'BRAKE\_MIN (ms)'; h.Title = names{i};
end
exportgraphics(fig, 'sweep_result.png', 'Resolution', 130);
fprintf('Đã lưu sweep_result.csv, sweep_result.png\n');

if APPLY_INI
    update_ini(INI_FILE, 'crash_dv_kmh', sprintf('%.1f', pick.crash_dv_kmh));
    update_ini(INI_FILE, 'brake_min_ms', sprintf('%d', pick.brake_min_ms));
    fprintf('Đã ghi ngưỡng mới vào %s (nhớ chép lại lên Pi bằng tools/deploy.sh)\n', INI_FILE);
end
