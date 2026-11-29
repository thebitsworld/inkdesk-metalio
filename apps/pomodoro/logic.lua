-- Pomodoro rules, without smudge.* calls (tested on a computer: test/lua_apps).
-- A cycle: focus, short break, focus, ... and a long break after every
-- `rounds` focus sessions. Times are in seconds of the wall clock (os.time()),
-- so the timer keeps going while the reader rests or the app is closed.

local P = {}

P.FOCUS, P.SHORT, P.LONG = 1, 2, 3
P.NAMES = { "Tập trung", "Nghỉ ngắn", "Nghỉ dài" }

function P.new(cfg)
    return {
        cfg = cfg or { focus = 25, short = 5, long = 15, rounds = 4 },
        phase = P.FOCUS,
        done = 0,          -- focus sessions finished in this cycle
        running = false,
        ends = 0,          -- os.time() when the running phase ends
        left = nil,        -- seconds left while paused (nil: the whole phase)
    }
end

function P.length(s, phase)
    local c = s.cfg
    local m = phase == P.FOCUS and c.focus or (phase == P.SHORT and c.short or c.long)
    return m * 60
end

-- Seconds left now.
function P.remaining(s, now)
    if s.running then return math.max(0, s.ends - now) end
    return s.left or P.length(s, s.phase)
end

function P.start(s, now)
    if s.running then return end
    s.ends = now + P.remaining(s, now)
    s.left = nil
    s.running = true
end

function P.pause(s, now)
    if not s.running then return end
    s.left = P.remaining(s, now)
    s.running = false
end

function P.reset(s)
    s.running = false
    s.left = nil
end

-- The phase after this one (a focus session counts as done).
local function advance(s)
    if s.phase == P.FOCUS then
        s.done = s.done + 1
        if s.done >= s.cfg.rounds then
            s.phase = P.LONG
        else
            s.phase = P.SHORT
        end
    else
        if s.phase == P.LONG then s.done = 0 end
        s.phase = P.FOCUS
    end
end

-- Skip to the next phase; it runs if this one was running.
function P.skip(s, now)
    local was = s.running
    advance(s)
    s.left = nil
    s.running = false
    if was then P.start(s, now) end
end

-- Moves on through every phase that ended by `now` (the next one starts where
-- the last ended). Returns how many focus sessions finished.
function P.tick(s, now)
    local focus = 0
    local guard = 0
    while s.running and now >= s.ends and guard < 100 do
        guard = guard + 1
        local ended = s.ends
        if s.phase == P.FOCUS then focus = focus + 1 end
        advance(s)
        s.ends = ended + P.length(s, s.phase)
    end
    return focus
end

function P.encode(s)
    local c = s.cfg
    return table.concat({ c.focus, c.short, c.long, c.rounds, s.phase, s.done, s.running and 1 or 0, s.ends,
        s.left or -1 }, ",")
end

function P.decode(text)
    local v = {}
    for n in string.gmatch(text or "", "-?%d+") do v[#v + 1] = tonumber(n) end
    if #v < 9 then return nil end
    local s = P.new({ focus = v[1], short = v[2], long = v[3], rounds = v[4] })
    s.phase, s.done, s.running, s.ends = v[5], v[6], v[7] == 1, v[8]
    if v[9] >= 0 then s.left = v[9] end
    if s.phase < 1 or s.phase > 3 then s.phase = P.FOCUS end
    return s
end

return P
