function S = score_marks(mark_t, mark_code, det_t, mark_end)
% SCORE_MARKS  Chấm điểm phát hiện theo nhãn hành động trong log IMU
%   nhãn 1 = lắc, 2 = gõ (phải phát hiện); 3 = cầm lên/đặt xuống, 4 = đi lại (không được báo)
%   Phát hiện đúng nếu nằm trong [bắt đầu - 1 s, kết thúc + 2 s] của nhãn lắc/gõ.
%   mark_end (tùy chọn): thời điểm kết thúc của nhãn dạng đoạn; bỏ trống = nhãn 1 thời điểm.

WIN_BEFORE = 1.0; WIN_AFTER = 2.0;
if nargin < 4, mark_end = mark_t; end
inwin = @(t, i) t >= mark_t(i) - WIN_BEFORE & t <= mark_end(i) + WIN_AFTER;
target   = ismember(mark_code, [1 2]);
handling = ismember(mark_code, [3 4]);

S.n_target = sum(target);
S.n_handling = sum(handling);
S.tp = 0;
for i = find(target(:))'
    S.tp = S.tp + any(inwin(det_t, i));
end
S.fp = 0; S.fp_handling = 0;
for k = 1:numel(det_t)
    ok = any(arrayfun(@(i) inwin(det_t(k), i), find(target(:))'));
    if ~ok
        S.fp = S.fp + 1;
        S.fp_handling = S.fp_handling + any(arrayfun(@(i) inwin(det_t(k), i), find(handling(:))'));
    end
end
S.recall    = S.tp / max(S.n_target, 1);
S.precision = (numel(det_t) - S.fp) / max(numel(det_t), 1);
end
