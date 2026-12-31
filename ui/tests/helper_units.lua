-- A unit whose blueprint names no model (FAF 3841's ZXA0003, the point that carries the factory of a Fatboy, an Atlantis, a Tempest, a
-- CZAR and the carriers) is not seen: no box, no life bar. The same match, the same second and the same view, once with nothing there
-- (/helper none), once with the unit alone on the ground (/helper zxa0003), once with a real unit (/helper uel0201: the picture must
-- differ, or the view shows nothing); the runner compares the end's pictures. /helper all: every unit that has such a point, to look at.
-- /side own (the default), enemy (the other army's, in sight of a tank of ours) or contact (the other army's, on our radar only).
--   moho64ui --init <init of FAF 3841> --prefs <a copy> --stage setup --size 1920x1080 --session <a match> --seed 7
--            --game-lua ui/tests/helper_units.lua --frames 3000 --screenshot <end.png> -- /helper <none | a unit | all> [/side <..>]    (a card)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local helper = (GetCommandLineArg("/helper", 1) or {})[1] or "none"
local side = (GetCommandLineArg("/side", 1) or {})[1] or "own"

ForkThread(function()
    local said
    AddConsoleOutputReciever(function(text) local _, _, s = string.find(text, "^HELPER (.+)$") if s then said = s end end)
    while GetGameTimeSeconds() < 3 do WaitFrames(5) end
    ExecLuaInSim("dofile", "ui/tests/helper_units_sim.lua")
    WaitFrames(5)
    ExecLuaInSim("HelperUnits", { which = helper, side = side })
    for i = 1, 200 do if said then break end WaitFrames(1) end
    local _, _, x, z, n = string.find(said or "", "([%d.]+) ([%d.]+) (%d+)")
    check("the units asked for stand on the map", tonumber(n), ({ none = 0, all = 7 })[helper] or 1)
    if x then
        GetCamera("WorldCamera"):SnapTo({ tonumber(x), 20, tonumber(z) }, { 0, 1.0, 0 }, helper == "all" and 150 or 30)
    end
    ConExecute("UI_RenderUnitBars true")
    while GetGameTimeSeconds() < 12 do WaitFrames(1) end
    SessionRequestPause()
    WaitFrames(30)
    check("the view is still there", GetCamera("WorldCamera") ~= nil, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
