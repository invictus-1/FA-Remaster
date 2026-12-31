-- A unit whose blueprint names no model (FAF 3841's ZXA0003, the point that carries the factory of a Fatboy, an Atlantis, a Tempest, a
-- CZAR and the carriers) is not seen: no box, no life bar. The same match, the same second and the same view: a tank (/helper uel0201),
-- the same tank carrying that unit (/helper carried: the picture must be the same), nothing (/helper none: it must differ, or the view
-- shows nothing); the runner compares the end's pictures. /helper all: every unit that has such a point, to look at, and /helper dying: a
-- Fatboy killed a second before the picture.
-- /side own, enemy (the other army's, in sight of a tank of ours) or contact (the other army's, on our radar only).
--   moho64ui --init <init of FAF 3841> --prefs <a copy> --stage setup --size 1920x1080 --session <a match> --seed 7
--            --game-lua ui/tests/helper_units.lua --frames 3000 --screenshot <end.png> -- /helper <none | a unit | carried | dying | all> /side <own | enemy | contact>    (a card)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local helper = (GetCommandLineArg("/helper", 1) or {})[1] or "none"
local side = (GetCommandLineArg("/side", 1) or {})[1] or "own"

check("the run was told what to show", GetCommandLineArg("/helper", 1) and GetCommandLineArg("/side", 1) and true, true)

ForkThread(function()
    local said
    AddConsoleOutputReciever(function(text) local _, _, s = string.find(text, "^HELPER (.+)$") if s then said = s end end)
    while GetGameTimeSeconds() < 3 do WaitFrames(5) end
    ExecLuaInSim("dofile", "ui/tests/helper_units_sim.lua")
    WaitFrames(5)
    ExecLuaInSim("HelperUnits", { which = helper, side = side })
    for i = 1, 200 do if said then break end WaitFrames(1) end
    local _, _, x, y, z, n = string.find(said or "", "([%d.]+) ([%d.]+) ([%d.]+) (%d+)")
    check("the units asked for stand on the map", tonumber(n), ({ none = 0, all = 7 })[helper] or 1)
    -- (the match's opening moves the camera itself in the first seconds: the view is set after it, and the place is checked)
    while GetGameTimeSeconds() < 10 do WaitFrames(1) end
    local camera = GetCamera("WorldCamera")
    if x then camera:SnapTo({ tonumber(x), tonumber(y), tonumber(z) }, nil, helper == "all" and 150 or 30) end
    ConExecute("UI_RenderUnitBars true")
    while GetGameTimeSeconds() < 12 do WaitFrames(1) end
    SessionRequestPause()
    WaitFrames(30)
    local at = camera:GetFocusPosition()
    LOG("TEST note: the view looks at " .. at[1] .. " " .. at[3] .. ", asked " .. tostring(x) .. " " .. tostring(z))
    check("the view is on the place", x ~= nil and math.abs(at[1] - x) < 5 and math.abs(at[3] - z) < 5, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
