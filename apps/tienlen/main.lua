-- Tien Len (Tiến lên miền Nam) for Xteink Pokemon (Lua app): you against
-- three computer players. The rules live in logic.lua, dealing and moves in
-- game.lua, the computer players in ai.lua and saving in save.lua. The table
-- screen is two modules, view.lua (drawing) and input.lua, and the start
-- menu is tlmenu.lua. Only one screen module - or the computer players
-- while they move - is in memory at a time: all of it at once does not fit
-- the X3. This file holds the state and the flow.
--
-- Buttons (X3/X4): Left/Right move along your cards and on to the Play and
-- Pass buttons, Confirm picks a card (or presses the button under the
-- cursor); the side buttons are shortcuts: Down plays the picked cards, Up
-- passes. Back opens the menu. Touch (X4 Pro): tap cards to pick them, tap
-- Play or Pass.

local T = smudge.dofile("logic.lua")

-- State shared with the screen modules.
local S = {
    LEVELS = { "Normal", "Hard" },
    NAMES = { "You", "East", "North", "West" },
    PLACES = { "1st", "2nd", "3rd", "4th" },
    w = 480, h = 800, m = {}, touch = false,
    L = {},           -- layout
    level = 1,
    game = nil,
    sel = {},         -- picked cards: sel[card] = true
    cursor = 1,       -- 1..#hand: a card; #hand + 1: Play; #hand + 2: Pass
    note = nil,       -- why a play was refused
    points = { 0, 0, 0, 0 },
    handsPlayed = 0,
    leader = 0,       -- who leads the next hand (0: the 3 of spades)
    stats = {},       -- per level: { won, played }
    want = "menu",    -- the screen to show: "menu" or "board"
    deal = nil,       -- a new hand at this level, dealt between screens
    link = nil,       -- two readers (link.lua): "host" keeps the hand, "guest" sits North
}
local AI_STEP_MS = 800

local screen, screenName = nil, nil
local stepDue, drawn = nil, false

local function rand(n) return math.random(1, n) end

-- game.lua, loaded for the moment it is needed: callers keep it in a local.
function S.rules() return smudge.dofile("game.lua")(T) end

function S.saveTable()
    if S.link then return end -- a game on two readers keeps its own points
    local p = S.points
    smudge.save("pts", string.format("%d,%d,%d,%d,%d", p[1], p[2], p[3], p[4], S.handsPlayed))
    smudge.save("lead", tostring(S.leader))
end

function S.saveGame()
    local text = ""
    if S.link then return end
    if S.game and not S.game.over then text = S.level .. "#" .. smudge.dofile("save.lua")(T).serialize(S.game) end
    smudge.save("game", text)
end

-- Starts the computer players' moves when it is their turn.
function S.wake()
    local g = S.game
    if S.link == "guest" then return end -- the host's reader moves the computer players
    if g and not g.over and g.turn ~= 1 and not (S.link and g.turn == 3) then
        stepDue, drawn = smudge.millis() + AI_STEP_MS, false
    end
end

function S.show(name)
    S.want = name
    if name == "menu" then
        stepDue = nil
        S.saveGame()
    end
    smudge.request_update()
end

-- After a real move (G: game.lua, already loaded by the caller).
function S.afterMove(G)
    local g = S.game
    if g.over then
        local pts = G.handPoints(g)
        for s = 1, 4 do S.points[s] = S.points[s] + pts[s] end
        S.handsPlayed = S.handsPlayed + 1
        S.leader = g.order[1]
        if not S.link then
            local st = S.stats[S.level]
            st[2] = st[2] + 1
            if S.leader == 1 then st[1] = st[1] + 1 end
            smudge.save("st" .. S.level, st[1] .. "," .. st[2])
        end
        S.saveTable()
        S.saveGame()
    end
    S.linkSend()
    S.wake()
    smudge.request_update()
end

-- Two readers -------------------------------------------------------------------

-- The host sends the table after every change.
function S.linkSend()
    if S.link ~= "host" or not S.game then return end
    local msg = "s" .. smudge.dofile("link.lua")(T).encode(S.game, S.points)
    if not smudge.link_send(msg) then smudge.log("table not sent (" .. #msg .. " bytes)") end
end

-- A play (or a pass) of the player in seat 1 of this reader: the guest sends it to the host.
-- Returns why it was refused, or nil.
function S.humanMove(pass, cards)
    local g = S.game
    if not g or g.over or g.turn ~= 1 then return "Not your turn" end
    if S.link == "guest" then
        if smudge.link_state() ~= "paired" then return "Not connected" end
        smudge.link_send(pass and "x" or ("p" .. smudge.dofile("link.lua")(T).cardsText(cards)))
        return nil
    end
    local G = S.rules()
    local why
    if pass then why = G.pass(g, 1) else why = G.play(g, 1, cards) end
    if why then return why end
    S.afterMove(G)
    return nil
end

function S.linkStart()
    if smudge.has_link and smudge.has_link() then smudge.link_pair() end
end

local function linkEnd(note)
    S.link = nil
    S.NAMES[3] = "North"
    local p1, p2, p3, p4, n = smudge.load("pts", ""):match("^(%d+),(%d+),(%d+),(%d+),(%d+)$")
    if n then S.points, S.handsPlayed = { tonumber(p1), tonumber(p2), tonumber(p3), tonumber(p4) }, tonumber(n) end
    S.note = note
    S.wake() -- North is the computer again
    smudge.request_update()
end

function S.linkLeave()
    if not S.link then return end
    smudge.link_close()
    linkEnd(nil)
end

function on_link(event, data)
    if event == "paired" then
        S.link = data
        S.NAMES[3] = data == "host" and "Friend" or "Host"
        S.points, S.handsPlayed, S.leader = { 0, 0, 0, 0 }, 0, 0
        S.sel, S.note = {}, nil
        if data == "host" then
            S.deal = S.level
            S.show("board")
        end
        smudge.request_update()
    elseif event == "message" and S.link == "guest" then
        local kind, rest = data:sub(1, 1), data:sub(2)
        if kind == "s" then
            local g, pts = smudge.dofile("link.lua")(T).decode(rest, true)
            if g then
                local before = S.game and #(S.game.hands[1] or {})
                S.game, S.points = g, pts
                if before ~= #g.hands[1] then S.sel = {} end
                S.cursor = math.min(S.cursor, #g.hands[1] + 2)
                S.note = nil
                if S.want ~= "board" then S.show("board") end
            end
        elseif kind == "r" then
            S.note = rest
        end
        smudge.request_update()
    elseif event == "message" and S.link == "host" then
        local g = S.game
        local kind, rest = data:sub(1, 1), data:sub(2)
        if kind == "d" then
            if g and g.over then
                S.deal = S.level
                smudge.request_update()
            end
            return
        end
        if not g or g.over or g.turn ~= 3 then return end
        local G = S.rules()
        local why
        if kind == "x" then
            why = G.pass(g, 3)
        else
            local cards = smudge.dofile("link.lua")(T).textCards(rest)
            if cards then why = G.play(g, 3, cards) else why = "?" end
        end
        if why then
            smudge.link_send("r" .. why)
        else
            S.afterMove(G)
        end
    elseif (event == "lost" or event == "closed") and S.link then
        linkEnd(event == "lost" and "Lost the other reader" or "The other reader left")
    end
end

-- Test hooks for the host test (tools/host-render/test_lua_apps.cc).
local function testHook(btn)
    if btn == "test_host" then
        smudge.save("test_code", smudge.link_host() or "")
    elseif btn == "test_join" then
        smudge.link_join(smudge.load("test_code", ""))
    elseif btn == "test_auto" then -- on this reader's turn: what the computer would play
        local g = S.game
        if not g or g.over or g.turn ~= 1 then return true end
        local c = smudge.dofile("ai.lua")(T).choose(g, 1, 1, rand)
        if not c or S.humanMove(false, c) then S.humanMove(true) end
    elseif btn == "test_next" then -- the hand is over: the host deals the next one
        if S.link == "host" and S.game and S.game.over then
            S.deal = S.level
            smudge.request_update()
        end
    elseif btn == "test_state" then
        local g = S.game
        local K = smudge.dofile("link.lua")(T)
        -- From the host's side on both readers, to compare.
        local text = g and K.encode(g, S.points) or ""
        if S.link == "guest" and g then
            local hg, hp = K.decode(text, true)
            text = K.encode(hg, hp)
        end
        smudge.save("test_state_" .. tostring(S.link), text)
    else
        return false
    end
    return true
end

-- The picked cards, in hand order.
function S.selected()
    local out = {}
    for _, c in ipairs(S.game.hands[1]) do
        if S.sel[c] then out[#out + 1] = c end
    end
    return out
end

-- Layout ---------------------------------------------------------------------

local function layout()
    local L, m, h, w = S.L, S.m, S.h, S.w
    local top = m.top_padding + m.header_height + 6
    L.top = top
    L.cw, L.ch, L.lift = 56, 84, 20
    L.handY = h - m.button_hints_height - 14 - L.ch
    L.btnW, L.btnH = 140, 50
    L.btnY = L.handY - L.lift - 10 - L.btnH
    L.playX, L.passX = w // 2 - L.btnW - 10, w // 2 + 10
    L.boxW, L.boxH = 150, 58
    L.tcw, L.tch = 60, 86
    -- The table (a line of text, the cards, a line under them) centred
    -- between the seats and the buttons.
    local above = top + 104 + L.boxH + 14
    L.tableY = math.max(above, (above + L.btnY - (L.tch + 70)) // 2)
end

-- Spacing of n cards cw wide in `width`.
function S.rowStep(n, cw, width)
    if n <= 1 then return 0 end
    return math.min(cw + 4, (width - cw) // (n - 1))
end

-- x of your card k of n, and the spacing.
function S.handX(k, n)
    local L = S.L
    local step = S.rowStep(n, L.cw, S.w - 24)
    return (S.w - (step * (n - 1) + L.cw)) // 2 + (k - 1) * step, step
end

-- Screens --------------------------------------------------------------------

-- Loads a screen module ("tlmenu", "view" or "input"), dropping the other
-- first; a new hand asked for is dealt in between.
local function loadScreen(name)
    if screenName == name and not S.deal then return end
    screen, screenName = nil, nil
    collectgarbage("collect")
    if S.deal then
        S.level, S.deal, S.game = S.deal, nil, nil
        collectgarbage("collect")
        local G = S.rules()
        S.game = G.new(rand, S.leader > 0 and S.leader or nil)
        S.sel, S.cursor, S.note = {}, 1, nil
        if S.game.over then S.afterMove(G) else S.linkSend() S.wake() end -- an instant win at the deal
        G = nil
        collectgarbage("collect")
    end
    screen = smudge.dofile(name .. ".lua")(T, S)
    screenName = name
end

-- The computer players' moves: one at a time, or all of them once you are
-- out. The screen goes first to make room, and the players' module and
-- game.lua take turns: they are never in memory together.
local function step()
    local g = S.game
    if not g or g.over or g.turn == 1 or (S.link and g.turn == 3) then return end
    screen, screenName = nil, nil
    repeat
        collectgarbage("collect")
        local seat = g.turn
        local AI = smudge.dofile("ai.lua")(T)
        local c = AI.choose(g, seat, S.level, rand)
        AI = nil
        collectgarbage("collect")
        local G = S.rules()
        if not c or G.play(g, seat, c) then
            if G.pass(g, seat) then G.play(g, seat, { g.hands[seat][1] }) end
        end
        if g.over or not g.out[1] or S.link then -- on two readers the guest sees every move
            S.note = nil
            S.afterMove(G)
        end
        G = nil
    until g.over or not g.out[1] or (S.link and g.turn == 3)
end

-- Callbacks ------------------------------------------------------------------

function on_init()
    S.w, S.h = smudge.get_bounds()
    S.m = smudge.get_metrics()
    S.touch = smudge.has_touch()
    layout()
    math.randomseed(smudge.millis() + smudge.time())
    for i = 1, #S.LEVELS do
        local a, b = (smudge.load("st" .. i, "0,0")):match("(%d+),(%d+)")
        S.stats[i] = { tonumber(a) or 0, tonumber(b) or 0 }
    end
    local p1, p2, p3, p4, n = smudge.load("pts", ""):match("^(%d+),(%d+),(%d+),(%d+),(%d+)$")
    if n then S.points, S.handsPlayed = { tonumber(p1), tonumber(p2), tonumber(p3), tonumber(p4) }, tonumber(n) end
    S.leader = tonumber(smudge.load("lead", "0")) or 0
    local lv, data = smudge.load("game", ""):match("^(%d)#(.+)$")
    if data then
        S.game = smudge.dofile("save.lua")(T).deserialize(data)
        S.level = math.max(1, math.min(#S.LEVELS, tonumber(lv) or 1))
        collectgarbage("collect")
    end
    S.show("menu")
end

function on_draw()
    smudge.clear()
    loadScreen(S.want == "menu" and "tlmenu" or "view")
    screen.draw()
    if stepDue then drawn = true end
end

function on_update()
    if S.want == "board" and stepDue and drawn and smudge.millis() >= stepDue then
        stepDue = nil
        step()
    end
end

function on_exit()
    screen, screenName = nil, nil
    collectgarbage("collect")
    S.saveGame()
end

function on_button(btn, pressed)
    if not pressed then return end
    if testHook(btn) then return end
    loadScreen(S.want == "menu" and "tlmenu" or "input")
    screen.button(btn)
end

function on_tap(x, y)
    loadScreen(S.want == "menu" and "tlmenu" or "input")
    screen.tap(x, y)
end
