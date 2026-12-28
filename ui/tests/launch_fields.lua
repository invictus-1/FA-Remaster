-- What a launch without a lobby (LaunchSinglePlayerSession: a campaign operation, /map) writes into a new game's options
-- (ui/app/game_session.cpp LaunchSinglePlayer): big groups' paths unless the original's way is chosen (RemasterPathWork), a launch's own
-- choice first. Each launch here names no map, so it is refused right after its options are written
-- (src/sim/session.cpp SessionFromSinglePlayerInfo): no game starts, and the options are looked at. (A map that is not
-- there is no such refusal: the launch begins to load, and every later one is refused before its options.)
--   moho64ui --init <init.lua> --stage frontend --lua ui/tests/launch_fields.lua --frames 60 --log out.log
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local Prefs = import('/lua/user/prefs.lua')
local simOrder, pathWork = Prefs.GetOption('remaster_sim_order'), Prefs.GetOption('remaster_path_work')
Prefs.SetOption('remaster_sim_order', 'parallel')
local function launch(what, options, mods)
    local info = { scenarioInfo = { file = "/maps/not_there/not_there_scenario.lua", Options = options }, teamInfo = {}, scenarioMods = mods }
    local ok, why = pcall(LaunchSinglePlayerSession, info)
    check(what .. ": refused as it names no map", tostring(ok) .. " " ..
        tostring(string.find(tostring(why), "the scenario names no map", 1, true) ~= nil), "false true")
    local written = info.scenarioInfo.Options or {}
    check(what .. ": its options were written", written.RemasterSimOrder, "parallel")
    return written
end
-- (a start stores every option's default in the profile: taken out again here, for a profile without the key)
check("the option's default, stored by the start", pathWork, 'fast')
local stored = Prefs.GetFromCurrentProfile('options')
stored.remaster_path_work = nil
Prefs.SetToCurrentProfile('options', stored)
check("the profile holds no choice now", GetOptions('remaster_path_work'), nil)
check("no choice: set off together", launch("no choice", {}).RemasterPathWork, 'fast')
Prefs.SetOption('remaster_path_work', 'original')
check("the original's way chosen: no field", launch("the original's way", {}).RemasterPathWork, nil)
Prefs.SetOption('remaster_path_work', 'fast')
check("chosen: written", launch("chosen", {}).RemasterPathWork, 'fast')
check("written where the launch brought no options", launch("no options", nil).RemasterPathWork, 'fast')
local o = launch("the launch's own", { RemasterPathWork = 'original', Other = 'x', [1] = 'a number as its key' })
check("a launch's own choice goes first", o.RemasterPathWork, 'original')
check("its other options stay", tostring(o.Other) .. " " .. tostring(o[1]), "x a number as its key")
-- a mod whose computer players can think apart (a think.lua in its folder: our variant of M28AI; docs/deviations.md 36)
local plain, thinks = { location = "/mods/not_there", uid = "a" }, nil
for _, mod in import('/lua/mods.lua').AllMods() do
    if DiskGetFileInfo(mod.location .. "/think.lua") then thinks = mod end
end
LOG("TEST note: a mod with a think.lua: " .. tostring(thinks and thinks.location))
check("no mods: nothing of thinking apart", launch("no mods", {}).RemasterThinkApart, nil)
check("a mod without the file: nothing", launch("a mod without the file", {}, { plain }).RemasterThinkApart, nil)
local low = GetCommandLineArg("/low_memory", 0) and true or false  -- (the job's second run: MOHO64UI_MEMORY_GB=8)
if thinks then
    check("the mod that asks for it: " .. (low and "not on a PC with little memory" or "written"),
        launch("the mod that asks", {}, { plain, thinks }).RemasterThinkApart, not low and 'teams' or nil)
    check("what the launch brought stands", launch("its own word", { RemasterThinkApart = 'off' }, { thinks }).RemasterThinkApart, 'off')
    -- (the original's order: nothing; `launch` checks for our order, so by hand)
    local info = { scenarioInfo = { file = "/maps/not_there/not_there_scenario.lua", Options = { RemasterSimOrder = 'original' } }, teamInfo = {}, scenarioMods = { thinks } }
    pcall(LaunchSinglePlayerSession, info)
    check("not in the original's order", info.scenarioInfo.Options.RemasterThinkApart, nil)
    info = { scenarioInfo = { file = "/maps/not_there/not_there_scenario.lua", type = 'campaign', Options = {} }, teamInfo = {}, scenarioMods = { thinks } }
    pcall(LaunchSinglePlayerSession, info)
    check("nor in a mission (its order is ours)", tostring(info.scenarioInfo.Options.RemasterSimOrder) .. " " .. tostring(info.scenarioInfo.Options.RemasterThinkApart), "parallel nil")
end
Prefs.SetOption('remaster_sim_order', simOrder)
Prefs.SetOption('remaster_path_work', pathWork)
LOG("TEST done: " .. failed .. " failed")
