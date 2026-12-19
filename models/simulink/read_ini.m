function cfg = read_ini(path)
% READ_INI  Đọc file .ini đơn giản thành struct: cfg.<section>.<key> = giá trị
%   Giá trị là số (nếu đọc được thành số, kể cả 0x68) hoặc chuỗi.
%   Bỏ qua dòng trống, dòng bắt đầu bằng ; hoặc #, và chú thích sau " ;".
%
%   cfg = read_ini('../../config/dashcam.ini');  cfg.detector.crash_g  -> 2.5

txt = fileread(path);
lines = regexp(txt, '\r?\n', 'split');
cfg = struct();
sec = 'global';
for i = 1:numel(lines)
    s = strtrim(lines{i});
    if isempty(s) || s(1) == ';' || s(1) == '#', continue; end
    k = regexp(s, '\s;', 'once');                 % chú thích cuối dòng
    if ~isempty(k), s = strtrim(s(1:k-1)); end
    if s(1) == '[' && s(end) == ']'
        sec = matlab.lang.makeValidName(strtrim(s(2:end-1)));
        if ~isfield(cfg, sec), cfg.(sec) = struct(); end
        continue;
    end
    eq = strfind(s, '=');
    if isempty(eq), continue; end
    key = matlab.lang.makeValidName(strtrim(s(1:eq(1)-1)));
    val = strtrim(s(eq(1)+1:end));
    if startsWith(val, '0x') || startsWith(val, '0X')
        num = hex2dec(val(3:end));
    else
        num = str2double(val);
    end
    if ~isnan(num), cfg.(sec).(key) = num; else, cfg.(sec).(key) = val; end
end
end
