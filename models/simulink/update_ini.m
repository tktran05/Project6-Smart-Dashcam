function update_ini(path, key, value)
% UPDATE_INI  Thay giá trị của một khóa trong file ini, giữ nguyên phần chú thích.
%   update_ini('../../config/dashcam.ini', 'crash_dv_kmh', '8.0')
txt = fileread(path);
pat = ['(?m)^(\s*' key '\s*=\s*)[^\s;]+'];
if isempty(regexp(txt, pat, 'once')), error('Không thấy khóa %s trong %s', key, path); end
txt = regexprep(txt, pat, ['$1' value], 'once');
fid = fopen(path, 'w');
fwrite(fid, txt);
fclose(fid);
end
