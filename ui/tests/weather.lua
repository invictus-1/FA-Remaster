-- The console's `weather` (ours, 2026-12-29): the weather this player's picture shows, the match untouched by it.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --session <a session> --game-lua ui/tests/weather.lua --day 12 --weather clear --log out.log
-- It needs the world's picture (no --no-world). Every check logs "TEST ok ..." or "TEST FAIL ...".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local heard = {}
AddConsoleOutputReciever(function(text) if string.find(text, "^weather:") then table.insert(heard, text) end end)
local function say(command)
    heard = {}
    ConExecute(command)
    return table.concat(heard, "|")
end
local function begins(text, with) return string.sub(text, 1, string.len(with)) == with end

ForkThread(function()
    WaitSeconds(3)
    local list = "clear, fair, cloudy, overcast, rain, storm, fog, snow, showers, auto"
    local alone = say("weather")
    check("alone: the match's own is set", begins(alone, "weather: auto (the match's own). Choices: "), true)
    check("alone: the choices", string.find(alone, list, 1, true) ~= nil, true)
    check("rain", begins(say("weather rain"), "weather: rain, in your picture only"), true)
    check("alone, with rain set", begins(say("weather"), "weather: rain. Choices"), true)
    check("a strength", begins(say("weather Snow 40"), "weather: snow at 40 %"), true)
    check("a strength with its sign", begins(say("weather storm 70%"), "weather: storm at 70 %"), true)
    check("a strength that is none", say("weather rain hard"), "weather: the strength is a number from 0 to 100")
    check("a strength too large", say("weather rain 400"), "weather: the strength is a number from 0 to 100")
    check("what was set stays after a wrong one", begins(say("weather"), "weather: storm. Choices"), true)
    check("an unknown kind", say("weather hail"), 'weather: there is no "hail". Choices: ' .. list)
    check("weather_rain, as he tried it", begins(say("weather_rain"), "weather: rain, in"), true)
    check("weather_fog with a strength", begins(say("weather_fog 30"), "weather: fog at 30 %"), true)
    check("rain, as he tried it", begins(say("rain"), "weather: rain, in"), true)
    check("snow", begins(say("snow"), "weather: snow, in"), true)
    check("storm", begins(say("storm"), "weather: storm, in"), true)
    check("auto", say("weather auto"), "weather: auto (the match's own)")
    check("off is auto", say("weather off"), "weather: auto (the match's own)")
    check("after auto", begins(say("weather"), "weather: auto (the match's own). Choices"), true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
