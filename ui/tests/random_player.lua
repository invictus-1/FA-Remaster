-- A player who does anything at any time (the deep bug check, 2026-12-24): several matches in one run of the program, in
-- them clicks, drags, wheel, key actions, units made and given orders, every option switched to any of its values, the
-- window's size changed, pause and speed, quick saves, a save loaded in the middle, the match started over, back to the
-- menu and into another one on another map with another faction. All from one number, so a run can be made again.
-- It checks nothing by itself but that it comes to its end: what counts is the log (script errors, warnings, a freeze's
-- record) and how the program ends.
--   moho64ui --stage frontend --lua ui/tests/random_player.lua --game-lua ui/tests/random_player.lua --frames 200000
--            --prefs <a copy> --log out.log -- /player <number> /steps <how many steps in all> [/calm] [/debug]
-- /calm: no option is switched and no size changed (what is left of a fault without them?).
-- Each step is a line "PLAYER <n>: ..."; the state goes from match to match in the preferences (moho64ui_random_player).
local Prefs = import('/lua/user/prefs.lua')
local function Arg(name, other) return (GetCommandLineArg(name, 1) or {})[1] or other end
local inGame = rawget(_G, "SessionIsActive") and SessionIsActive()
local run = tostring(Arg("/player", "1"))
local steps = tonumber(Arg("/steps", "600"))
local calm = HasCommandLineArg("/calm")
local state = GetPreference("moho64ui_random_player", nil)
if type(state) ~= "table" or state.run ~= run then state = {run = run, n = 0, a = 1 + math.mod(tonumber(run) * 7919, 30000), b = 1 + math.mod(tonumber(run) * 104, 30000), c = 77, match = 0, saves = 0} end
-- (our own numbers: math.random and Random belong to the game's scripts, which would draw from them too)
local function Draw(m)  -- 0 .. m - 1 (three small generators, Wichmann and Hill: the game's Lua counts in 32-bit floats, exact to 2^24)
    state.a = math.mod(171 * state.a, 30269)
    state.b = math.mod(172 * state.b, 30307)
    state.c = math.mod(170 * state.c, 30323)
    return math.min(m - 1, math.floor(math.mod(state.a / 30269 + state.b / 30307 + state.c / 30323, 1) * m))
end
local function Pick(list) return list[Draw(table.getn(list)) + 1] end
local function Keep() SetPreference("moho64ui_random_player", state) SavePreferences() end
local function Say(text) state.n = state.n + 1 LOG("PLAYER " .. state.n .. ": " .. text) end
local function End(why)
    LOG("TEST ok   " .. state.n .. " steps in " .. state.match .. " matches: " .. why)
    LOG("TEST done: 0 failed")
    SetPreference("moho64ui_random_player", nil)
    SavePreferences()
    WaitSeconds(1)
    ExitApplication()
end
local function SaveFile(name) return GetSpecialFilePath(Prefs.GetCurrentProfile().Name, name, "SaveGame") end
local maps = {"/maps/SCMP_009/SCMP_009_scenario.lua", "/maps/SCMP_012/SCMP_012_scenario.lua", "/maps/SCMP_019/SCMP_019_scenario.lua",
              "/maps/SCMP_037/SCMP_037_scenario.lua", "/maps/X1MP_002/X1MP_002_scenario.lua", "/maps/SCMP_016/SCMP_016_scenario.lua"}

-- The options that belong to the PC and not to the picture or the game: left alone.
local leave = {primary_adapter = true, secondary_adapter = true, selectedlanguage = true, remaster_graphics_api = true, remaster_graphics_card = true}
local options
local function SwitchOption()
    if not options then
        options = {}
        for _, tab in import('/lua/options/options.lua').options do
            for _, item in tab.items do
                if item.key and item.set and item.type ~= 'button' and not leave[item.key] then table.insert(options, item) end
            end
        end
        table.sort(options, function(a, b) return a.key < b.key end)
    end
    local item, value = Pick(options), nil
    local custom = item.custom or {}
    if type(custom.states) == 'table' and table.getn(custom.states) > 0 then value = Pick(custom.states).key
    elseif custom.max then value = custom.min + (custom.max - custom.min) * Draw(5) / 4
    else return end
    Say("option " .. item.key .. " = " .. tostring(value))
    item.set(item.key, value, false)
end

if not inGame then
    ForkThread(function()
        WaitSeconds(1)
        if state.n >= steps then return End("ended in the menu") end
        if not calm then for i = 1, Draw(6) do SwitchOption() WaitSeconds(0.1) end end
        if state.saved and Draw(4) == 0 then
            Say("load " .. state.saved .. " in the menu")
            Keep()
            local ok, code, text = LoadSavedGame(SaveFile(state.saved))
            if ok then return end
            Say("it does not load: " .. tostring(code) .. " " .. tostring(text))
        end
        local map = Pick(maps)
        state.match = state.match + 1
        Say("match " .. state.match .. " on " .. map)
        Keep()
        import('/lua/SinglePlayerLaunch.lua').StartCommandLineSession(map, false)
    end)
    return
end

-- Units of all four factions, of each layer and size.
local kinds = {"uel0201", "ual0303", "url0303", "xsl0401", "uel0401", "uel0105", "url0208", "ual0309", "xsl0309", "uea0303", "ura0104",
               "xsa0402", "uaa0310", "ues0302", "urs0201", "xss0302", "ueb0101", "ueb2301", "uab4202", "urb5202", "xsb2402", "ueb1303",
               "uab1103", "xeb2402", "url0402", "ueb4203", "xrl0403", "uas0401", "uea0101", "ueb0304", "ueb2305", "uel0001"}
local modes = {"RULEUCC_Move", "RULEUCC_Attack", "RULEUCC_Patrol", "RULEUCC_Guard", "RULEUCC_Reclaim", "RULEUCC_Capture", "RULEUCC_Nuke",
               "RULEUCC_Tactical", "RULEUCC_Transport", "RULEUCC_Teleport", "RULEUCC_Repair", "RULEUCC_Ferry", "RULEUCC_Overcharge"}
local sizes = {{1920, 1080}, {1280, 720}, {1024, 768}, {3440, 1440}, {800, 600}, {640, 480}, {2560, 1600}, {320, 200}, {1080, 1920}, {3840, 2160}, {5120, 700}}
local width, height = GetFrame(0).Width(), GetFrame(0).Height()
local function Spot() return Draw(math.max(1, math.floor(GetFrame(0).Width()))), Draw(math.max(1, math.floor(GetFrame(0).Height()))) end
local actions
local function KeyAction()
    if not actions then
        actions = {}
        local found = import('/lua/keymap/keyactions.lua').keyActions
        for name, a in found do
            local text = type(a) == 'table' and string.lower(tostring(a.action)) or ''
            -- (what ends the program or the match, crashes it on purpose or goes out of the program is not a player's step)
            if text ~= '' and not string.find(text, 'exit') and not string.find(text, 'quit') and not string.find(text, 'crash')
                and not string.find(text, 'restart') and not string.find(text, 'report') and not string.find(text, 'openurl')
                and not string.find(text, 'reload')
                and not string.find(text, 'quickload') and not string.find(text, 'quick_load') and not string.find(string.lower(tostring(name)), 'quick_load') then  -- (a load has a step of its own: it keeps the numbers going)
                table.insert(actions, {name = name, text = a.action})
            end
        end
        table.sort(actions, function(a, b) return tostring(a.name) < tostring(b.name) end)
    end
    local a = Pick(actions)
    Say("key action " .. tostring(a.name) .. ": " .. tostring(a.text))
    ConExecute(a.text)
end
local step = {
    {8, function() local x, y = Spot() Say("pointer " .. x .. " " .. y) moho64ui_MouseMove(x, y) end},
    {10, function()
        local x, y, b = Spot()
        b = Pick({"Left", "Left", "Right", "Right", "Middle"})
        Say(b .. " click " .. x .. " " .. y)
        moho64ui_MouseMove(x, y) moho64ui_MouseButton(b, true, x, y)
        if Draw(3) == 0 then WaitFrames(1 + Draw(50)) end
        moho64ui_MouseButton(b, false, x, y)
    end},
    {8, function()
        local x, y = Spot()
        local u, v = Spot()
        local b = Pick({"Left", "Right", "Middle"})
        Say(b .. " drag " .. x .. " " .. y .. " to " .. u .. " " .. v)
        moho64ui_MouseMove(x, y) moho64ui_MouseButton(b, true, x, y)
        WaitFrames(1 + Draw(4)) moho64ui_MouseMove(math.floor((x + u) / 2), math.floor((y + v) / 2))
        WaitFrames(1 + Draw(40))
        if Draw(4) == 0 then moho64ui_MouseButton("Left", true, u, v) moho64ui_MouseButton("Left", false, u, v) end
        moho64ui_MouseMove(u, v) WaitFrames(1) moho64ui_MouseButton(b, false, u, v)
    end},
    {5, function() local x, y = Spot() local n = Pick({1, -1, 5, -5}) Say("wheel " .. n .. " at " .. x .. " " .. y) moho64ui_MouseWheel(x, y, n) end},
    {12, KeyAction},
    {8, function()
        local x, y = Spot()
        local kind, army = Pick(kinds), Pick({0, 0, 0, 1})
        Say("make " .. kind .. " for " .. army .. " at " .. x .. " " .. y)
        ConExecuteSave("CreateUnit " .. kind .. " " .. army .. " " .. x .. " " .. y)
    end},
    {5, function() local c = Pick({"MOBILE", "ALLUNITS", "STRUCTURE", "ENGINEER", "AIR", "NAVAL", "COMMAND", "FACTORY"})
        Say("select " .. c) UISelectionByCategory(c, Draw(3) == 0, Draw(3) == 0, false, false) end},
    {4, function() local m = Pick(modes) Say("mode " .. m) import('/lua/ui/game/commandmode.lua').StartCommandMode("order", {name = m}) end},
    {12, function() if not calm then SwitchOption() end end},
    {3, function() if calm then return end local s = Pick(sizes) Say("size " .. s[1] .. " x " .. s[2]) moho64ui_Resize(s[1], s[2]) end},
    {3, function() if SessionIsPaused() then Say("go on") SessionResume() else Say("pause") SessionRequestPause() end end},
    {3, function() local r = Pick({-10, 0, 0, 5, 10, 50}) Say("speed " .. r) SetGameSpeed(r) end},
    {2, function() local a = Pick({-1, 0, 1, 0, 0}) Say("look through army " .. a) ConExecute("SetFocusArmy " .. a) end},
    {2, function()
        state.saves = state.saves + 1
        local name = "Random" .. math.mod(state.saves, 2)
        Say("save " .. name) import('/lua/ui/game/gamemain.lua').QuickSave(name) state.saved = name WaitSeconds(1)
    end},
}
local all = 0
for _, s in step do all = all + s[1] end

ForkThread(function()
    WaitSeconds(2)
    local stay = 40 + Draw(160)  -- (steps in this match)
    while true do
        if state.n >= steps then return End("ended in a match") end
        stay = stay - 1
        if stay < 0 then
            local how = Draw(state.saved and 5 or 3)
            if SessionIsPaused() and Draw(2) == 0 then SessionResume() end
            if how == 0 then Say("start over") Keep() RestartSession() return end
            if how >= 3 then
                Say("load " .. state.saved .. " in the match")
                Keep()
                local ok, code, text = LoadSavedGame(SaveFile(state.saved))
                if ok then return end
                Say("it does not load: " .. tostring(code) .. " " .. tostring(text))
                state.saved = nil
            end
            Say("to the menu") Keep() ExitGame() return
        end
        local at = Draw(all)
        for _, s in step do
            at = at - s[1]
            if at < 0 then ForkThread(s[2]) break end  -- (in a thread of its own: an error in one step is not the player's end, and steps overlap)
        end
        WaitSeconds(0.05 * (1 + Draw(8)))
    end
end)
