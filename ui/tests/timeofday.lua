-- The console's `timeofday` (ours, 2026-12-29): the hour this player's picture shows, the match untouched by it.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --session <a session> --game-lua ui/tests/timeofday.lua --day 9 --day-length 1200 --weather clear --log out.log
-- After "--": /maplight: a match in the map's own light (run without --day). It needs the world's picture (no --no-world).
-- The match is started over at the end: the hour asked for is forgotten. Every check logs "TEST ok ..." or "TEST FAIL ...".
local failed = GetPreference("moho64ui_test_timeofday_failed", 0)
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local maplight = GetCommandLineArg("/maplight", 0) and true or false
local heard = {}
AddConsoleOutputReciever(function(text) if string.find(text, "^timeofday:") or string.find(text, "^weather:") then table.insert(heard, text) end end)
local function say(command)
    heard = {}
    ConExecute(command)
    return table.concat(heard, "|")
end
local function begins(text, with) return string.sub(text, 1, string.len(with)) == with end
local function shown() return moho64ui_PhotoMode().moment.hour end
local function near(hour, want) return math.abs(hour - want) < 0.02 end
-- the match's own hour now (a day of 1200 seconds begun at 9)
local function own() return math.mod(9 + GameTick() * 0.1 / 1200 * 24, 24) end
-- (the hour glides there by the wall clock, a run without a window runs faster than it: waited for by what is shown)
local function arrive(want)
    for i = 1, 6000 do
        if want == -1 and shown() < 0 or want ~= -1 and near(shown(), want or own()) then break end
        WaitFrames(1)
    end
    WaitFrames(5)
end
local choices = "Choices: dawn, day, dusk, night, auto, or an hour from 0 to 24: timeofday 18.5"

ForkThread(function()
    WaitSeconds(3)
    if GetPreference("moho64ui_test_timeofday_again", false) then
        SetPreference("moho64ui_test_timeofday_again", false)
        SetPreference("moho64ui_test_timeofday_failed", 0)
        SavePreferences()
        check("started over: forgotten", string.find(say("timeofday"), "auto", 1, true) ~= nil, true)
        check("started over: the match's own hour shows", maplight and shown() or near(shown(), own()), maplight and -1 or true)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    local alone = say("timeofday")
    if maplight then
        check("alone, in the map's own light", alone, "timeofday: auto (the map's own light, which has no hour). " .. choices)
        check("the weather says how to get a day", string.find(say("weather rain"), "timeofday day", 1, true) ~= nil, true)
        check("no hour", shown(), -1)
    else
        check("alone: the match's own", string.find(alone, " (auto, the match's own). " .. choices, 1, true) ~= nil, true)
        check("the match's own hour shows", near(shown(), own()), true)
    end
    check("an hour and a half", say("timeofday 18.5"), "timeofday: 18:30, in your picture only. \"timeofday auto\" brings the match's own back")
    WaitSeconds(0.5)
    local way = shown()
    LOG("TEST note half a second on the way: " .. way)
    if maplight then check("from the map's light at once", near(way, 18.5), true)
    else check("on its way there, not at once", way > own() + 0.05 and way < 18.49, true) end
    arrive(18.5)
    check("it is there", near(shown(), 18.5), true)
    check("alone, with an hour set", say("timeofday"), "timeofday: 18:30. " .. choices)
    WaitSeconds(3)
    check("it stands still", near(shown(), 18.5), true)
    check("rain with it", begins(say("weather rain"), "weather: rain, in your picture only"), true)
    WaitSeconds(2)
    check("rain leaves the hour", near(shown(), 18.5), true)
    for _, one in { { "dawn", 6.5, "6:30" }, { "day", 12, "12:00" }, { "Dusk", 17.5, "17:30" }, { "NIGHT", 0, "0:00" }, { "18:15", 18.25, "18:15" }, { "24", 0, "0:00" }, { "6", 6, "6:00" }, { "23.999", 23.999, "0:00" } } do
        check(one[1], begins(say("timeofday " .. one[1]), "timeofday: " .. one[3] .. ", in your picture only"), true)
        arrive(one[2])
        check(one[1] .. ": shown", near(shown(), one[2]), true)
    end
    check("timeofday_dusk, as the weather's", begins(say("timeofday_dusk"), "timeofday: 17:30, in"), true)
    arrive(17.5)
    for _, wrong in { "25", "-1", "noonish", "12x", "12:75", "nan", "1e9", "0x10z" } do
        check("wrong: " .. wrong, say("timeofday " .. wrong), 'timeofday: there is no "' .. wrong .. '". ' .. choices)
    end
    check("what was set stays after a wrong one", near(shown(), 17.5), true)
    check("and the rain", begins(say("weather"), "weather: rain. Choices"), true)
    -- (the photo mode has its own moment over it, and gives this one back)
    ConExecute("remaster_photo_mode on")
    WaitSeconds(0.5)
    check("photo mode begins with the hour shown", near(shown(), 17.5), true)
    moho64ui_PhotoModeSet({ hour = 3 })
    WaitSeconds(0.5)
    check("photo mode's own hour", near(shown(), 3), true)
    ConExecute("remaster_photo_mode off")
    WaitSeconds(1)
    check("after photo mode the hour asked for", near(shown(), 17.5), true)
    -- the match's own again
    check("auto", say("timeofday auto"), "timeofday: auto (the match's own)")
    arrive(maplight and -1 or nil)
    if maplight then check("auto: the map's own light", shown(), -1)
    else check("auto: the match's own hour, gone on meanwhile", near(shown(), own()), true) end
    if not maplight then check("the rain goes on", begins(say("weather"), "weather: rain. Choices"), true) end
    say("timeofday off")
    say("timeofday night")
    arrive(0)
    check("set again before the match starts over", near(shown(), 0), true)
    SetPreference("moho64ui_test_timeofday_again", true)
    SetPreference("moho64ui_test_timeofday_failed", failed)
    SavePreferences()
    RestartSession()
end)
