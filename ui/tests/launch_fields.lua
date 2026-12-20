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
local function launch(what, options)
    local info = { scenarioInfo = { file = "/maps/not_there/not_there_scenario.lua", Options = options }, teamInfo = {} }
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
Prefs.SetOption('remaster_sim_order', simOrder)
Prefs.SetOption('remaster_path_work', pathWork)
LOG("TEST done: " .. failed .. " failed")
