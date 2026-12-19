% DASHCAM_PARAMS  Thông số bộ phát hiện – ĐỌC TỪ config/dashcam.ini (nguồn duy nhất,
% chung với chương trình C trên Pi và mô hình SystemC). Không gõ tay giá trị ở đây.
%
% Có thể đặt INI_FILE trước khi gọi để dùng file khác.

if ~exist('INI_FILE', 'var')
    INI_FILE = fullfile(fileparts(mfilename('fullpath')), '..', '..', 'config', 'dashcam.ini');
end
cfg = read_ini(INI_FILE);

IMU_HZ         = cfg.imu.rate_hz;
CALIB_S        = cfg.imu.calib_s;               % số giây đầu để đo vector trọng lực g0
CRASH_DV_KMH   = cfg.detector.crash_dv_kmh;     % va chạm: ΔV >= ... km/h (EDR, 49 CFR 563)
CRASH_WINDOW_S = cfg.detector.crash_window_ms / 1000;  % ... trong cửa sổ 150 ms
BRAKE_G        = cfg.detector.brake_g;          % a_long lọc < BRAKE_G ...
BRAKE_MIN_MS   = cfg.detector.brake_min_ms;     %   ... kéo dài >= BRAKE_MIN_MS -> phanh gấp
LPF_ALPHA      = cfg.detector.lpf_alpha;        % lọc IIR: y = y + alpha*(x - y)
COOLDOWN_S     = cfg.detector.cooldown_s;       % gộp va chạm trong cửa sổ này
STILL_G        = cfg.detector.still_g;          % ngưỡng "đứng yên" để cập nhật trọng lực
GRAVITY_TAU_S  = cfg.detector.gravity_tau_s;    % hằng số thời gian cập nhật trọng lực; 0 = tắt
AXIS_NAMES     = 'xyz';
LONG_AXIS      = find(AXIS_NAMES == lower(cfg.detector.long_axis));  % 1 = x, 2 = y, 3 = z
LONG_SIGN      = sign(cfg.detector.long_sign);
if isfield(cfg, 'recording') && isfield(cfg.recording, 'demo_mode') && cfg.recording.demo_mode
    CRASH_DV_KMH = cfg.detector.demo_crash_dv_kmh;   % chế độ demo (giống config.c)
end

% đại lượng suy ra – tính GIỐNG detector_init() trong detector.c
TS          = 1 / IMU_HZ;
CALIB_N     = max(1, round(CALIB_S * IMU_HZ));
WIN_N       = min(256, max(1, round(CRASH_WINDOW_S * IMU_HZ)));
if GRAVITY_TAU_S > 0, BETA = 1 / (GRAVITY_TAU_S * IMU_HZ); else, BETA = 0; end
BRAKE_MIN_S = BRAKE_MIN_MS / 1000;
T_EPS       = 1e-6;                              % giống T_EPS trong detector.c

fprintf(['dashcam_params: %s\n  crash dV >= %.1f km/h trong %.0f ms, brake < %.2f g trong >= %d ms, ' ...
    'alpha = %.2f, cooldown = %.1f s, gravity tau = %.1f s, truc %c\n'], INI_FILE, CRASH_DV_KMH, ...
    CRASH_WINDOW_S * 1000, BRAKE_G, BRAKE_MIN_MS, LPF_ALPHA, COOLDOWN_S, GRAVITY_TAU_S, AXIS_NAMES(LONG_AXIS));
