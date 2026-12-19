function build_event_detector()
% BUILD_EVENT_DETECTOR  Dựng mô hình Simulink + Stateflow của bộ phát hiện sự kiện,
% GIỐNG HỆT thuật toán trong src/detector.c, lưu thành dashcam_event_detector.slx
%
%   [ax ay az] ─► Mux ─► MATLAB Function "SignalProc" ─┬─► mag    (|a_dyn|) ────┐
%                        (hiệu chỉnh 2 s, theo dõi      ├─► dv     (ΔV 150 ms) ──┤
%                         trọng lực, cửa sổ ΔV,          └─► long_f (gia tốc dọc  ├─► Stateflow "EventDetector"
%                         lọc IIR gia tốc dọc)                       đã lọc) ───┤   IDLE / BRAKE_CANDIDATE /
%   Digital Clock ─► t ──────────────────────────────────────────────────────────┘   EVENT / COOLDOWN
%
% Chạy:  build_event_detector   (rồi run_event_detector để mô phỏng)

mdl = 'dashcam_event_detector';
evalin('base', 'dashcam_params');
evalin('base', 'if ~exist(''imu_tend'',''var''), imu_tend = 10; end');

if bdIsLoaded(mdl), close_system(mdl, 0); end
if exist([mdl '.slx'], 'file'), delete([mdl '.slx']); end
new_system(mdl);
open_system(mdl);
set_param(mdl, 'Solver', 'FixedStepDiscrete', 'FixedStep', 'TS', 'StopTime', 'imu_tend');

%% ---- Nguồn: dữ liệu IMU từ workspace ([t, giá trị]) ----
names = {'ax', 'ay', 'az'};
for i = 1:3
    add_block('simulink/Sources/From Workspace', [mdl '/' names{i}], ...
        'VariableName', ['imu_' names{i}], 'SampleTime', 'TS', ...
        'Position', [30, 40 + (i-1)*60, 100, 70 + (i-1)*60]);
end
add_block('simulink/Signal Routing/Mux', [mdl '/Mux'], 'Inputs', '3', 'Position', [150, 40, 155, 190]);
for i = 1:3
    add_line(mdl, [names{i} '/1'], ['Mux/' num2str(i)], 'autorouting', 'on');
end

%% ---- Xử lý tín hiệu: MATLAB Function (từng bước như detector.c) ----
blk = [mdl '/SignalProc'];
add_block('simulink/User-Defined Functions/MATLAB Function', blk, 'Position', [220, 60, 400, 180]);
rt = sfroot;
em = rt.find('-isa', 'Stateflow.EMChart', 'Path', blk);
em.Script = signal_proc_code();
em.ChartUpdate = 'DISCRETE';
em.SampleTime = 'TS';
for p = {'RATE_HZ', 'CALIB_N', 'WIN_N', 'BETA', 'STILL_G', 'LONG_AXIS', 'LONG_SIGN', 'LPF_ALPHA'}
    d = em.find('-isa', 'Stateflow.Data', 'Name', p{1});
    d.Scope = 'Parameter';
end
evalin('base', 'RATE_HZ = IMU_HZ;');
add_line(mdl, 'Mux/1', 'SignalProc/1', 'autorouting', 'on');

%% ---- thời gian ----
add_block('simulink/Sources/Digital Clock', [mdl '/Clock'], 'SampleTime', 'TS', ...
    'Position', [300, 240, 360, 270]);

%% ---- Stateflow chart ----
add_block('sflib/Chart', [mdl '/EventDetector'], 'Position', [520, 60, 700, 280]);
m  = rt.find('-isa', 'Simulink.BlockDiagram', 'Name', mdl);
ch = m.find('-isa', 'Stateflow.Chart', 'Name', 'EventDetector');
ch.ActionLanguage = 'MATLAB';
ch.ChartUpdate    = 'DISCRETE';
ch.SampleTime     = 'TS';
ch.UserSpecifiedStateTransitionExecutionOrder = true;

addData(ch, 'mag',       'Input',  1);
addData(ch, 'dv',        'Input',  2);
addData(ch, 'long_f',    'Input',  3);
addData(ch, 't',         'Input',  4);
addData(ch, 'state_out', 'Output', 1);
addData(ch, 'event_out', 'Output', 2);
addData(ch, 'kind',      'Output', 3);   % 1 = crash, 2 = brake
addData(ch, 't_cand',    'Local',  []);
addData(ch, 't_cool',    'Local',  []);
for p = {'CRASH_DV_KMH', 'BRAKE_G', 'BRAKE_MIN_S', 'COOLDOWN_S', 'T_EPS'}
    addData(ch, p{1}, 'Parameter', []);
end

sIdle = addState(ch, 'IDLE',            [ 40,  60, 170, 70], 'state_out = 0; event_out = 0;');
sCand = addState(ch, 'BRAKE_CANDIDATE', [ 40, 260, 170, 70], 'state_out = 1; t_cand = t;');
sEvt  = addState(ch, 'EVENT',           [400,  60, 170, 70], 'state_out = 2; event_out = 1; t_cool = t;');
sCool = addState(ch, 'COOLDOWN',        [400, 260, 170, 70], 'state_out = 3; event_out = 0;');

t0 = Stateflow.Transition(ch);
t0.Destination = sIdle;
t0.DestinationOClock = 0;
t0.SourceEndpoint = t0.DestinationEndpoint - [0 30];
t0.Midpoint = t0.DestinationEndpoint - [0 15];

crash = '(dv >= CRASH_DV_KMH)';
% thứ tự ưu tiên giống switch-case trong detector.c
addTrans(ch, sIdle, sEvt,  ['[' crash ']{kind = 1;}'],                            1, 2, 10);
addTrans(ch, sIdle, sCand, '[long_f < BRAKE_G]',                                 2, 7, 11);
addTrans(ch, sCand, sEvt,  ['[' crash ']{kind = 1;}'],                            1, 1,  8);
addTrans(ch, sCand, sIdle, '[long_f >= BRAKE_G]',                                2, 1,  5);
addTrans(ch, sCand, sEvt,  '[t - t_cand >= BRAKE_MIN_S - T_EPS]{kind = 2;}',      3, 2,  7);
addTrans(ch, sEvt,  sCool, '',                                                   1, 6,  0);
addTrans(ch, sCool, sCool, ['[' crash ']{t_cool = t;}'],                          1, 4,  2);  % gộp
addTrans(ch, sCool, sIdle, '[t - t_cool >= COOLDOWN_S - T_EPS]',                  2, 9,  4);

add_line(mdl, 'SignalProc/1', 'EventDetector/1', 'autorouting', 'on');
add_line(mdl, 'SignalProc/2', 'EventDetector/2', 'autorouting', 'on');
add_line(mdl, 'SignalProc/3', 'EventDetector/3', 'autorouting', 'on');
add_line(mdl, 'Clock/1',      'EventDetector/4', 'autorouting', 'on');

%% ---- ghi ra workspace ----
outs = {'state_log', 'event_log', 'kind_log'};
for i = 1:3
    add_block('simulink/Sinks/To Workspace', [mdl '/' outs{i}], 'VariableName', outs{i}, ...
        'SaveFormat', 'Array', 'Position', [780, 110 + (i-1)*60, 860, 140 + (i-1)*60]);
    add_line(mdl, ['EventDetector/' num2str(i)], [outs{i} '/1'], 'autorouting', 'on');
end
sig = {'mag_log', 'dv_log', 'long_log'};
for i = 1:3
    add_block('simulink/Sinks/To Workspace', [mdl '/' sig{i}], 'VariableName', sig{i}, ...
        'SaveFormat', 'Array', 'Position', [520, 320 + (i-1)*50, 600, 345 + (i-1)*50]);
    add_line(mdl, ['SignalProc/' num2str(i)], [sig{i} '/1'], 'autorouting', 'on');
end
add_block('simulink/Sinks/Scope', [mdl '/Scope'], 'NumInputPorts', '3', 'Position', [780, 320, 820, 400]);
add_line(mdl, 'SignalProc/2',    'Scope/1', 'autorouting', 'on');
add_line(mdl, 'SignalProc/3',    'Scope/2', 'autorouting', 'on');
add_line(mdl, 'EventDetector/1', 'Scope/3', 'autorouting', 'on');

save_system(mdl);
fprintf('Đã tạo %s.slx\n', mdl);
end

%% ===================== mã của khối MATLAB Function =====================
function code = signal_proc_code()
code = strjoin({
'function [mag, dv, long_f] = SignalProc(a, RATE_HZ, CALIB_N, WIN_N, BETA, STILL_G, LONG_AXIS, LONG_SIGN, LPF_ALPHA)'
'% Giống từng bước detector_update() trong src/detector.c'
'persistent n s g0 g0m prev win pos fill wsum lf'
'if isempty(n)'
'    n = 0; s = zeros(3,1); g0 = zeros(3,1); g0m = 0; prev = zeros(3,1);'
'    win = zeros(3,256); pos = 1; fill = 0; wsum = zeros(3,1); lf = 0;'
'end'
'a = a(:);'
'% 1. hiệu chỉnh ban đầu'
'if n < CALIB_N'
'    s = s + a; n = n + 1;'
'    if n == CALIB_N, g0 = s / n; g0m = sqrt(g0(1)^2 + g0(2)^2 + g0(3)^2); end'
'    prev = a; mag = 0; dv = 0; long_f = 0;'
'    return;'
'end'
'% 2. theo dõi trọng lực khi đứng yên'
'st = a - prev;'
'still = abs(sqrt(a(1)^2 + a(2)^2 + a(3)^2) - g0m) < STILL_G && sqrt(st(1)^2 + st(2)^2 + st(3)^2) < STILL_G;'
'if still && BETA > 0, g0 = g0 + BETA * (a - g0); end'
'prev = a;'
'% 3. tín hiệu'
'dyn = a - g0;'
'mag = sqrt(dyn(1)^2 + dyn(2)^2 + dyn(3)^2);'
'if fill == WIN_N, wsum = wsum - win(:, pos); end'
'win(:, pos) = dyn; wsum = wsum + dyn;'
'if fill < WIN_N, fill = fill + 1; end'
'pos = pos + 1; if pos > WIN_N, pos = 1; end'
'dv = sqrt(wsum(1)^2 + wsum(2)^2 + wsum(3)^2) * 9.80665 / RATE_HZ * 3.6;'
'lf = lf + LPF_ALPHA * (LONG_SIGN * dyn(LONG_AXIS) - lf);'
'long_f = lf;'
'end'
}, newline);
end

%% ===================== hàm phụ =====================
function d = addData(ch, name, scope, port)
d = Stateflow.Data(ch);
d.Name  = name;
d.Scope = scope;
if ~strcmp(scope, 'Parameter')
    d.DataType = 'double';
    if ~isempty(port), d.Port = port; end
end
end

function s = addState(ch, name, pos, entryAction)
s = Stateflow.State(ch);
s.Name = name;
s.Position = pos;
s.LabelString = sprintf('%s\nentry: %s', name, entryAction);
end

function t = addTrans(ch, src, dst, label, order, srcClock, dstClock)
t = Stateflow.Transition(ch);
t.Source = src;
t.Destination = dst;
t.SourceOClock = srcClock;
t.DestinationOClock = dstClock;
t.LabelString = label;
t.ExecutionOrder = order;
end
