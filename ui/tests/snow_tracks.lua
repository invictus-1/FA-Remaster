-- snow_tracks.lua: Tracks in Snow off means no tracks at all (it did nothing while Ground Detail was on, whose deep tracks
-- take the snow tracks' place), on brings them back, and neither goes over another look being set.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --session <any> --game-lua ui/tests/snow_tracks.lua --size 640x360
local failed, ok = 0, 0
local function check(what, good, more)
    if good then ok = ok + 1 LOG("TEST ok   " .. what) else failed = failed + 1 LOG("TEST FAIL " .. what .. (more and (": " .. tostring(more)) or "")) end
end
local logic = import('/lua/options/optionslogic.lua')
local function Set(key, value)
    logic.FindOptionItem(key).set(key, value, false)
    WaitFrames(5)
end
local function Now()
    local world = moho64ui_DeviceState().world or {}
    return tostring(world.snowTracks) .. " " .. tostring(world.deepTracks)
end
local function Case(what, want) local now = Now() check(what, now == want, now .. ", wanted " .. want) end
ForkThread(function()
    while GameTick() < 10 do WaitFrames(1) end
    Set('remaster_ground_detail', 1) Set('remaster_snow_tracks', 1) Case("both on: deep tracks", "true true")
    Set('remaster_snow_tracks', 0) Case("Tracks in Snow off: none", "false false")
    Set('remaster_open_sea', 0) Set('remaster_open_sea', 1) Case("another look set: still none", "false false")
    Set('remaster_ground_detail', 0) Case("Ground Detail off too", "false false")
    Set('remaster_ground_detail', 1) Case("Ground Detail on again: still none", "false false")
    Set('remaster_snow_tracks', 1) Case("Tracks in Snow on: the deep tracks again", "true true")
    Set('remaster_ground_detail', 0) Case("Ground Detail off: the snow's own tracks", "true false")
    LOG(string.format("TEST done: %d failed (%d ok)", failed, ok))
    ExitApplication()
end)
