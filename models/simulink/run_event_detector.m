% RUN_EVENT_DETECTOR  Mô phỏng mô hình Stateflow trên một file IMU và vẽ kết quả.
%
%   run_event_detector                                                   % dữ liệu tổng hợp (mặc định)
%   csv_file = '../data/imu_real_labeled.csv';  run_event_detector       % log IMU thật ghi trên Pi
%
% Kết quả mong đợi với imu_synthetic.csv (trùng chương trình C và SystemC):
%   EVENT t=30.34 kind=brake      EVENT t=55.03 kind=crash   (cú gõ 6.7 g lúc 12 s KHÔNG báo)
% Với log thật có nhãn: in thêm recall / precision.

if ~exist('csv_file', 'var'), csv_file = fullfile('..', 'data', 'imu_synthetic.csv'); end
mdl = 'dashcam_event_detector';
dashcam_params;
params_struct;
if ~exist([mdl '.slx'], 'file'), build_event_detector; end

D = load_imu_csv(csv_file, CALIB_N);
fprintf('%s: %d mẫu, %.1f s\n', csv_file, numel(D.t), D.tend);
R = simulate_detector(D, P);

kname = {'crash', 'brake'};
fprintf('\n=== Sự kiện phát hiện bởi Stateflow ===\n');
for k = 1:numel(R.ev_t)
    fprintf('EVENT t=%.2f kind=%s\n', R.ev_t(k), kname{R.ev_kind(k)});
end
fprintf('Tổng: %d sự kiện\n', numel(R.ev_t));

mi = find(D.mark > 0);
if ~isempty(mi)
    S = score_marks(D.mk_t, D.mk_code, R.ev_t, D.mk_end);
    fprintf('Nhãn lắc/gõ: %d, bắt được: %d -> recall = %.0f%%\n', S.n_target, S.tp, 100*S.recall);
    fprintf('Nhãn cầm nắm/đi lại: %d, báo nhầm: %d (trong lúc cầm nắm: %d) -> precision = %.0f%%\n', ...
        S.n_handling, S.fp, S.fp_handling, 100*S.precision);
end

% ---- đồ thị ----
fig = figure('Name', 'Stateflow EventDetector', 'Position', [100 100 1000 650]);
subplot(3,1,1); plot(R.t, R.dv); hold on; yline(CRASH_DV_KMH, 'r--', 'CRASH\_DV');
ylabel('\DeltaV 150 ms (km/h)'); grid on; title('Stateflow – EventDetector (cùng thuật toán src/detector.c)');
subplot(3,1,2); plot(R.t, R.long_f); hold on; yline(BRAKE_G, 'r--', 'BRAKE\_G');
ylabel('a_{long} lọc (g)'); grid on;
subplot(3,1,3); stairs(R.t, R.state, 'LineWidth', 1); hold on;
plot(R.ev_t, 2 * ones(size(R.ev_t)), 'rv', 'MarkerFaceColor', 'r');
yticks(0:3); yticklabels({'IDLE','BRAKE\_CAND','EVENT','COOLDOWN'}); ylim([-0.3 3.3]);
xlabel('thời gian (s)'); grid on;
exportgraphics(fig, 'stateflow_result.png', 'Resolution', 130);
fprintf('Đã lưu stateflow_result.png\n');
