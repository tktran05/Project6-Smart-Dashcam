function D = load_imu_csv(csv_file, calib_n)
% LOAD_IMU_CSV  Đọc CSV IMU (từ Pi: t,ax,ay,az,gx,gy,gz,mark  hoặc tổng hợp: t,ax,ay,az)
% và chuẩn bị tín hiệu cho mô hình.
%   D.t, D.ax, D.ay, D.az, D.mark   – dữ liệu gốc (mark = 0 nếu file không có cột mark)
%   D.mk_t, D.mk_end, D.mk_code – nhãn: các dòng liên tiếp cùng mã = 1 đoạn
%   D.G0      – trung bình calib_n mẫu đầu (giống detector.c)
%   D.offset  – t của mẫu đầu; thời gian mô phỏng = t - offset
%   D.tend    – thời điểm cuối (thời gian mô phỏng)

T = readtable(csv_file);
D.t  = T.t;  D.ax = T.ax;  D.ay = T.ay;  D.az = T.az;
if ismember('mark', T.Properties.VariableNames), D.mark = T.mark; else, D.mark = zeros(size(D.t)); end
n = min(calib_n, numel(D.t));
D.G0     = [mean(D.ax(1:n)) mean(D.ay(1:n)) mean(D.az(1:n))];
D.offset = D.t(1);
D.tend   = D.t(end) - D.offset;
D.mk_t = []; D.mk_end = []; D.mk_code = [];
for i = 1:numel(D.t)
    c = D.mark(i);
    if c == 0, continue; end
    if i > 1 && D.mark(i-1) == c && ~isempty(D.mk_code) && D.mk_code(end) == c
        D.mk_end(end) = D.t(i);
    else
        D.mk_t(end+1) = D.t(i); D.mk_end(end+1) = D.t(i); D.mk_code(end+1) = c;
    end
end
end
