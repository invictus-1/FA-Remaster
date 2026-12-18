-- The unit inspector (the debugger's step B; /moho64ui/lua/inspector.lua, the host's moho64ui_DescribeUnit in
-- ui/user/replay_timeline.cpp): the panel shows the engine's description of the first selected unit and follows it
-- as the game runs; nothing selected, a unit that is not there, and closing are said; the rows are cut to their width.
-- Run as a live game:
--   moho64ui --init <init.lua> --stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/inspector.lua
--            --frames 3000 --replay-out <f> --log out.log [-- /inspect off]
-- With "/inspect off" the same game is played with the same selections and the panel never opened: the lab compares
-- the two runs' fingerprints (<f>.fp), every beat to 400 the same, the Lua heap's part too (the inspector only reads;
-- suite/inspector.sh). In the run with the panel every unit of the first 64 of each of 8 armies is described too, every 3
-- frames, so that the engine's description of working, moving and fighting units is in the proof, not only the
-- commander's.
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return cond() and true or false
end
local off = (GetCommandLineArg("/inspect", 1) or {})[1] == "off"

ForkThread(function()
    local I = import("/moho64ui/lua/inspector.lua")
    WaitFor(function() return GameTick() >= 20 end, 200000)
    UISelectionByCategory("COMMAND", false, false, false, false)
    local units = GetSelectedUnits() or {}
    check("our commander selected", table.getn(units), 1)
    local acu = units[1]
    local id = acu and tonumber(acu:GetEntityId())
    local bp = acu and acu:GetBlueprint().BlueprintId
    if not acu then
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    -- (in a window the game's own start clears the selection soon after: the commander selected again whenever the
    -- selection is empty, but while the test wants it empty)
    local keep = true
    ForkThread(function()
        while true do
            if keep and table.getn(GetSelectedUnits() or {}) == 0 then SelectUnits({ acu }) end
            WaitFrames(2)
        end
    end)
    if off then
        -- (the same game, the same selections, the panel never opened: the fingerprints' other half)
        WaitFor(function() return GameTick() >= 100 end, 200000)
        keep = false
        SelectUnits(nil)
        WaitFrames(30)
        SelectUnits({ acu })
        keep = true
        WaitFor(function() return GameTick() >= 420 end, 200000)
        check("the game ran to beat 420", GameTick() >= 420, true)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end

    -- the host's answer, asked directly (a run without a window: the beats run on this thread, so never "beat")
    check("the host's function is there", type(rawget(_G, "moho64ui_DescribeUnit")) == "cfunction" or type(rawget(_G, "moho64ui_DescribeUnit")) == "function", true)
    -- (in a window a beat may run on its own thread at this frame: then asked again at the next frames)
    local text, tick
    WaitFor(function() text, tick = moho64ui_DescribeUnit(id); return text ~= nil end, 60)
    check("the commander described", type(text), "string")
    check("its first line names it, its blueprint and the tick", string.find(text or "", "^unit 0x%x+ " .. tostring(bp) .. " army 1 tick " .. tostring(tick) .. " ") ~= nil, true)
    LOG("TEST note the simulation's tick " .. tostring(tick) .. ", the interface's GameTick " .. GameTick())
    check("the tick given is the game's (within a beat of the interface's)", type(tick) == "number" and math.abs(tick - GameTick()) <= 1, true)
    for _, part in { "orders ", "tasks ", "move: ", "weapon 1 ", "economy: ", "army: ", "intel: " } do
        check("it says " .. part, string.find(text or "", "\n%s*" .. part) ~= nil, true)
    end
    local none, why = moho64ui_DescribeUnit(987654)
    check("a unit that is not there: nil, gone", tostring(none) .. " " .. tostring(why), "nil gone")
    none, why = moho64ui_DescribeUnit(-1)
    check("an id out of range: nil, gone", tostring(none) .. " " .. tostring(why), "nil gone")
    none, why = moho64ui_DescribeUnit(4294967296)
    check("an id past 32 bits: nil, gone", tostring(none) .. " " .. tostring(why), "nil gone")

    -- while a beat runs on its own thread (pretended: a run without a window has none): never a look at the simulation,
    -- the answer nil, "beat" (the beats' thread has described nothing yet: the pretence runs no beat there)
    moho64ui_PretendBeat(true)
    local during, duringWhy = moho64ui_DescribeUnit(id)
    local waits = moho64ui_PretendBeat(false) or {}
    -- (nil, "beat" when the beats' thread has described nothing of it yet; in a window it may have: then its text)
    check("during a beat: nil, beat, or the beats' thread's description", (during == nil and duringWhy == "beat") or type(during) == "string", true)
    local looked = 0
    for _, w in waits do
        if string.find(w, "the unit inspector", 1, true) then looked = looked + 1 end
    end
    check("and the simulation not looked at", looked, 0)

    -- the rows: every row within the width, a long line cut at a space and going on indented
    local rows = I.Rows("unit 1\n  " .. string.rep("word ", 50) .. "\n  short")
    local widest = 0
    for _, r in rows do widest = math.max(widest, string.len(r)) end
    check("no row wider than 104", widest <= 104, true)
    check("the long line on three rows, the short one on its own", table.getn(rows), 5)
    check("a row that goes on is indented under its line", string.find(rows[3] or "", "^      word") ~= nil, true)
    check("the last row the short line", rows[5], "  short")

    -- the panel: open, the commander's text, followed as the game runs
    check("Open", I.Open(), true)
    check("the panel there", I.State.panel and not IsDestroyed(I.State.panel), true)
    check("it shows the commander", WaitFor(function() return I.State.id == id and I.State.tick end, 60), true)
    check("its first row the description's", string.find(I.State.lines[1] or "", "^unit 0x%x+ " .. tostring(bp)) ~= nil, true)
    local t1 = I.State.tick
    check("and follows the game: a later tick within 60 frames", WaitFor(function() return I.State.tick and I.State.tick > t1 end, 60), true)
    LOG("TEST note the panel's rows at tick " .. tostring(I.State.tick) .. ": " .. table.getn(I.State.lines) .. "; why " .. tostring(I.State.why) .. "; first row: " .. tostring(I.State.lines[1]))
    -- it keeps up: over 30 beats the panel showed most of them (in a window, beats on their own thread: those the
    -- beats' thread described)
    -- lag: the most beats the panel's text stood behind the game while it showed the selected commander (the beats'
    -- thread's description is a beat old, and the panel looks every 3 frames: 2 at most; the game's own start makes the
    -- commander unselectable for a while, about beats 40-50 in a run without a window, and the panel then rightly
    -- says "select a unit": not counted)
    local seen, from, back, prev, lag = {}, GameTick(), 0, false, 0
    WaitFor(function()
        if I.State.tick then
            seen[I.State.tick] = true
            if prev and I.State.tick < prev then back = back + 1 end
            prev = I.State.tick
        end
        if I.State.id == id and I.State.tick and table.getn(GetSelectedUnits() or {}) > 0 then lag = math.max(lag, GameTick() - I.State.tick) end
        return GameTick() >= from + 30
    end, 200000)
    local shown, list = 0, {}
    for t = from, from + 30 do
        if seen[t] then
            shown = shown + 1
            table.insert(list, tostring(t))
        end
    end
    LOG("TEST note the panel showed " .. shown .. " ticks of the 30 beats from " .. from .. ": " .. table.concat(list, " ") .. "; its text at most " .. lag .. " beats behind the game")
    check("it keeps up: its text never more than 2 beats behind the game", lag <= 2, true)
    check("and never shows an older tick after a newer one", back, 0)

    -- nothing selected: it says so; the commander again: shown again
    -- every unit of the first 64 of each army described every 3 frames until beat 420 (for the fingerprints' proof)
    local described, found = 0, {}
    ForkThread(function()
        while GameTick() < 420 do
            for army = 0, 7 do
                for serial = 0, 63 do
                    local t = moho64ui_DescribeUnit(army * 1048576 + serial, false)  -- (false: the panel's slot left to it)
                    if t then described = described + 1; found[army] = true end
                end
            end
            WaitFrames(3)
        end
    end)
    WaitFor(function() return GameTick() >= 100 end, 200000)
    keep = false
    SelectUnits(nil)
    local n = 0
    check("nothing selected: it says to select a unit", WaitFor(function() n = n + 1; return string.find(I.State.lines[1] or "", "select a unit") ~= nil end, 30), true)
    if n < 30 then WaitFrames(30 - n) end  -- (30 frames without a selection, as the run without the panel)
    SelectUnits({ acu })
    keep = true

    -- kept open with the commander until beat 420 (the fingerprints' half with the panel)
    WaitFor(function() return GameTick() >= 420 end, 200000)
    check("the game ran to beat 420 with it open", GameTick() >= 420, true)
    check("still showing the commander", I.State.id, id)
    local armies = 0
    for _ in found do armies = armies + 1 end
    LOG("TEST note " .. described .. " descriptions of other units, of " .. armies .. " armies")
    check("units of both players' armies described on the way (session_ai: the player and one AI)", tostring(found[0]) .. " " .. tostring(found[1]), "true true")

    -- closed, and the key's Toggle opens and closes it
    I.Close()
    check("Close: gone", I.State.panel, false)
    I.Toggle()
    check("Toggle opens it", I.State.panel ~= false and not IsDestroyed(I.State.panel), true)
    I.Toggle()
    check("and closes it", I.State.panel, false)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
