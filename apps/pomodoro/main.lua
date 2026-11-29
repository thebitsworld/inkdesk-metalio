-- Pomodoro: focus 25 minutes, a short break, and a long break after four.
-- Made for inkdesk (Metalio E-Ink4 Plus) and the Xteink readers.
-- The rules are in logic.lua. The time left is shown in minutes (seconds in
-- the last minute), so the e-paper is refreshed once a minute, not every
-- second. The reader stays awake while the timer runs.

local P = smudge.dofile("logic.lua")
local W, H = 480, 800
local s
local screen = "timer"   -- "timer" or "settings"
local buttons = {}       -- { x, y, w, h, action }
local shown = nil        -- what the screen shows now (redraw when it changes)
local notice, notice_until = nil, 0
local today_key, today_count = "", 0

local function now() return os.time() end

local function save()
    smudge.save("state", P.encode(s))
end

local function date_key()
    local d = smudge.get_date()
    return string.format("%04d-%02d-%02d", d.year, d.month, d.day)
end

local function load_today()
    today_key = date_key()
    local saved = smudge.load("today", "")
    local k, n = string.match(saved, "^(%S+) (%d+)$")
    today_count = (k == today_key) and tonumber(n) or 0
end

local function count_focus(n)
    if n <= 0 then return end
    if date_key() ~= today_key then load_today() end
    today_count = today_count + n
    smudge.save("today", today_key .. " " .. today_count)
end

-- What the timer reads: "24" minutes, or the seconds (by fives) in the last minute.
local function readout()
    local left = P.remaining(s, now())
    if left > 60 then
        return tostring((left + 59) // 60), "phút"
    end
    return tostring(math.max(0, ((left + 4) // 5) * 5)), "giây"
end

local function state_key()
    local a, b = readout()
    return table.concat({ screen, s.phase, s.done, tostring(s.running), a, b, today_count, notice or "",
        s.cfg.focus, s.cfg.short, s.cfg.long, s.cfg.rounds }, "|")
end

local function redraw()
    shown = nil
    smudge.request_update()
end

function on_init()
    W, H = smudge.get_bounds()
    s = P.decode(smudge.load("state", "")) or P.new()
    load_today()
    count_focus(P.tick(s, now()))
    smudge.prevent_sleep(s.running)
end

-- ---- Drawing ----

local function button(x, y, w, h, label, action, primary)
    smudge.rounded_rect(x, y, w, h, 12, true, primary and true or false)
    smudge.rounded_rect(x, y, w, h, 12, false, 3, true)
    local lh = smudge.line_height("ui12")
    smudge.text(x + w // 2, y + (h - lh) // 2, label, "ui12", "bold", "center", not primary)
    buttons[#buttons + 1] = { x, y, w, h, action }
end

-- A big digit as seven bars (the font sizes stop at 16 pt).
local SEG = { ["0"] = "abcdef", ["1"] = "bc", ["2"] = "abged", ["3"] = "abgcd", ["4"] = "fgbc", ["5"] = "afgcd",
    ["6"] = "afgedc", ["7"] = "abc", ["8"] = "abcdefg", ["9"] = "abcdfg" }
local function digit(ch, x, y, w, h, t)
    local on = SEG[ch] or ""
    local half = h // 2
    local bars = {
        a = { x + t, y, w - 2 * t, t }, d = { x + t, y + h - t, w - 2 * t, t }, g = { x + t, y + half - t // 2, w - 2 * t, t },
        f = { x, y + t, t, half - t }, b = { x + w - t, y + t, t, half - t },
        e = { x, y + half, t, half - t }, c = { x + w - t, y + half, t, half - t },
    }
    for k, r in pairs(bars) do
        if string.find(on, k, 1, true) then smudge.rect(r[1], r[2], r[3], r[4], true) end
    end
end

local function draw_timer()
    local label = P.NAMES[s.phase]
    smudge.header("Pomodoro", "Hôm nay: " .. today_count .. " phiên")
    local y = 105
    smudge.centered_text(y, label, "lexend16", "bold")
    y = y + 50
    -- The round dots: the focus sessions of this cycle.
    local r, gap = 9, 30
    local x0 = W // 2 - (s.cfg.rounds - 1) * gap // 2
    for i = 1, s.cfg.rounds do
        smudge.circle(x0 + (i - 1) * gap, y + r, r, i <= s.done)
    end
    y = y + 50
    -- The big number.
    local num, unit = readout()
    local dw, dh, t, dg = 90, 170, 16, 24
    local total = #num * dw + (#num - 1) * dg
    local dx = (W - total) // 2
    for i = 1, #num do
        digit(string.sub(num, i, i), dx + (i - 1) * (dw + dg), y, dw, dh, t)
    end
    y = y + dh + 16
    smudge.centered_text(y, unit .. (s.running and "" or " · đang dừng"), "ui12", "regular")
    y = y + 46
    -- Progress of the phase.
    local len = P.length(s, s.phase)
    local done = len - P.remaining(s, now())
    local bw = W - 80
    smudge.rounded_rect(40, y, bw, 22, 11, false, 2)
    local fill = math.floor((bw - 8) * done / math.max(1, len))
    if fill > 0 then smudge.rounded_rect(44, y + 4, math.max(14, fill), 14, 7, true) end
    y = y + 50
    if notice then
        local lines = smudge.wrapped_text(notice, W - 60, "ui10", "bold", 2)
        for i, l in ipairs(lines) do smudge.centered_text(y + (i - 1) * 26, l, "ui10", "bold") end
    end
    -- Buttons.
    local by = H - 250
    button(40, by, W - 80, 70, s.running and "Tạm dừng" or (s.left and "Tiếp tục" or "Bắt đầu"), "toggle", true)
    local hw = (W - 100) // 2
    button(40, by + 90, hw, 60, "Đặt lại", "reset")
    button(60 + hw, by + 90, hw, 60, "Bỏ qua", "skip")
    button(40, by + 170, hw, 56, "Cài đặt", "settings")
    button(60 + hw, by + 170, hw, 56, "Thoát", "exit")
end

local function stepper(y, label, value, unit, key)
    smudge.text(40, y + 14, label, "ui12", "bold")
    local bx = W - 40 - 3 * 56
    button(bx, y, 56, 56, "-", "dec_" .. key)
    smudge.text(bx + 56 + 28, y + 14, tostring(value), "ui12", "bold", "center")
    button(bx + 112, y, 56, 56, "+", "inc_" .. key)
    smudge.text(40, y + 44, unit, "small", "regular")
end

local function draw_settings()
    smudge.header("Pomodoro", "Cài đặt")
    local y = 110
    stepper(y, "Tập trung", s.cfg.focus, "phút", "focus")
    stepper(y + 100, "Nghỉ ngắn", s.cfg.short, "phút", "short")
    stepper(y + 200, "Nghỉ dài", s.cfg.long, "phút", "long")
    stepper(y + 300, "Nghỉ dài sau", s.cfg.rounds, "phiên tập trung", "rounds")
    local lines = smudge.wrapped_text("Đổi thời gian thì pha đang chạy được tính lại từ đầu.", W - 80, "ui10", "regular", 3)
    for i, l in ipairs(lines) do smudge.text(40, y + 400 + (i - 1) * 26, l, "ui10", "regular") end
    button(40, H - 110, W - 80, 70, "Xong", "back", true)
end

function on_draw()
    buttons = {}
    smudge.clear()
    if screen == "settings" then draw_settings() else draw_timer() end
    shown = state_key()
end

-- ---- Input and time ----

local LIMITS = { focus = { 5, 90, 5 }, short = { 1, 30, 1 }, long = { 5, 60, 5 }, rounds = { 2, 8, 1 } }

local function act(a)
    local t = now()
    if a == "toggle" then
        if s.running then P.pause(s, t) else P.start(s, t) end
        notice = nil
    elseif a == "reset" then
        P.reset(s)
        notice = nil
    elseif a == "skip" then
        P.skip(s, t)
        notice = nil
    elseif a == "settings" then
        screen = "settings"
    elseif a == "back" then
        screen = "timer"
    elseif a == "exit" then
        save()
        smudge.exit()
        return
    else
        local op, key = string.match(a, "^(%a+)_(%a+)$")
        local lim = LIMITS[key]
        if lim then
            local v = s.cfg[key] + (op == "inc" and lim[3] or -lim[3])
            s.cfg[key] = math.max(lim[1], math.min(lim[2], v))
            if key ~= "rounds" then
                s.left = nil
                if s.running then s.ends = t + P.length(s, s.phase) end
            end
            if s.done >= s.cfg.rounds then s.done = 0 end
        end
    end
    smudge.prevent_sleep(s.running)
    save()
    redraw()
end

function on_tap(x, y)
    for _, b in ipairs(buttons) do
        if smudge.in_rect(x, y, b[1], b[2], b[3], b[4]) then
            act(b[5])
            return
        end
    end
end

function on_button(btn, pressed)
    if not pressed then return end
    if btn == "back" then
        if screen == "settings" then act("back") else act("exit") end
    elseif btn == "confirm" then
        act("toggle")
    elseif btn == "right" or btn == "down" then
        act("skip")
    end
end

local last_check = 0
function on_update()
    local ms = smudge.millis()
    if ms - last_check < 1000 then return end
    last_check = ms
    if s.running then
        local before = s.phase
        local n = P.tick(s, now())
        if s.phase ~= before then
            count_focus(n)
            notice = (before == P.FOCUS) and ("Xong phiên tập trung. " .. P.NAMES[s.phase] .. " " ..
                P.length(s, s.phase) // 60 .. " phút.") or "Hết giờ nghỉ. Tập trung nào!"
            notice_until = now() + 120
            save()
            smudge.refresh(true) -- a full flash: something the eye catches across the room
        end
    end
    if notice and now() > notice_until then notice = nil end
    if state_key() ~= shown then smudge.request_update() end
end

function on_exit()
    save()
end
