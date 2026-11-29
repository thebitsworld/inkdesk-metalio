-- Tien Len on two readers (smudge.link_*). Usage:
--   local K = smudge.dofile("link.lua")(T)
-- The host's reader keeps the hand: it plays seat 1, the computer plays East
-- and West, and the guest sits North (seat 3). After every change the host
-- sends the whole table ("s" .. K.encode(g, points)); the guest turns it so
-- that it sits in seat 1 itself (seats 1<->3, 2<->4) and sends only its own
-- plays: "p" .. cards, "x" to pass, "d" for the next hand. A refused play
-- comes back as "r" .. why. Everything fits one message (under 200 bytes).

return function(T)
local K = {}

-- The other side's seat for a seat: across the table.
function K.turn(s)
    if not s or s < 1 or s > 4 then return s end
    return (s + 1) % 4 + 1
end

local function cardsText(cards)
    local t = {}
    for i, c in ipairs(cards or {}) do t[i] = string.char(48 + c) end
    return table.concat(t)
end
K.cardsText = cardsText

function K.textCards(s)
    local out = {}
    for i = 1, #(s or "") do
        local c = s:byte(i) - 48
        if c < 0 or c > 51 then return nil end
        out[i] = c
    end
    return out
end

local function b(v) return v and "1" or "0" end

-- turn|curBy|need3|passed|order|cur|h1|h2|h3|h4|over|lastSeat|lastPass|newRound|chop|instant|points|instantWhy
function K.encode(g, points)
    local passed, order = {}, {}
    for s = 1, 4 do passed[s] = b(g.passed[s]) end
    for i, s in ipairs(g.order) do order[i] = tostring(s) end
    local parts = { tostring(g.turn or 0), tostring(g.curBy or 0), b(g.need3), table.concat(passed),
        table.concat(order), cardsText(g.cur) }
    for s = 1, 4 do parts[#parts + 1] = cardsText(g.hands[s]) end
    parts[#parts + 1] = b(g.over)
    parts[#parts + 1] = tostring(g.lastSeat or 0)
    parts[#parts + 1] = b(g.lastPass)
    parts[#parts + 1] = b(g.newRound)
    parts[#parts + 1] = b(g.chop)
    parts[#parts + 1] = tostring(g.instant or 0)
    parts[#parts + 1] = table.concat(points, ",")
    parts[#parts + 1] = g.instantWhy or ""
    return table.concat(parts, "|")
end

-- The table from `text`, turned so that the reader decoding it sits in seat 1
-- when `turned` (the guest). Returns the game and the points, or nil.
function K.decode(text, turned)
    local f = {}
    for part in (text .. "|"):gmatch("([^|]*)|") do f[#f + 1] = part end
    if #f < 17 then return nil end
    local seat = turned and K.turn or function(s) return s end
    local g = { hands = {}, passed = {}, out = {}, order = {} }
    g.turn = seat(tonumber(f[1]) or 0)
    local curBy = tonumber(f[2]) or 0
    g.curBy = curBy > 0 and seat(curBy) or 0
    g.need3 = f[3] == "1"
    for s = 1, 4 do g.passed[seat(s)] = f[4]:sub(s, s) == "1" end
    for i = 1, #f[5] do
        local s = seat(tonumber(f[5]:sub(i, i)))
        g.order[i], g.out[s] = s, true
    end
    local cur = K.textCards(f[6])
    if cur and #cur > 0 then
        g.cur = cur
        g.ck, g.cl, g.ct = T.classify(cur)
    end
    for s = 1, 4 do
        local hand = K.textCards(f[6 + s])
        if not hand then return nil end
        table.sort(hand)
        g.hands[seat(s)] = hand
    end
    g.over = f[11] == "1"
    local last = tonumber(f[12]) or 0
    g.lastSeat = last > 0 and seat(last) or nil
    g.lastPass = f[13] == "1"
    g.newRound = f[14] == "1"
    g.chop = f[15] == "1"
    local inst = tonumber(f[16]) or 0
    if inst > 0 then
        g.instant = seat(inst)
        g.instantWhy = f[18]
    end
    local pts = {}
    for n in f[17]:gmatch("-?%d+") do pts[#pts + 1] = tonumber(n) end
    local points = { 0, 0, 0, 0 }
    for s = 1, 4 do points[seat(s)] = pts[s] or 0 end
    return g, points
end

return K
end
