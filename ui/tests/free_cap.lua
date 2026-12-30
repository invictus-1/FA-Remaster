-- The lobby's "Walls and Storage in the Unit Cap" in a running game (RemasterFreeCap, GitHub issue 15; 2026-12-30): at a full unit cap
-- walls and storages can still be made where they do not count, and cannot where they do; other units cannot either way.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --session <a game with cheats, UnitCap 20, RemasterFreeCap count or
--            walls_storage> --seed 7 --no-world --game-lua ui/tests/free_cap.lua --frames 6000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function count(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local n = 0
    for _, u in GetSelectedUnits() or {} do if u:GetBlueprint().BlueprintId == bp then n = n + 1 end end
    SelectUnits(nil)
    return n
end
ForkThread(function()
    WaitSeconds(6)
    local free = SessionGetScenarioInfo().Options.RemasterFreeCap == 'walls_storage'
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local p = GetArmyAvatars()[1]:GetPosition()
    local function make(bp, times, across)
        for i = 1, times do
            local at = view:Project({ p[1] + 14 + math.mod(i, 6) * 3, p[2], p[3] + across + math.floor(i / 6) * 3 })
            ConExecuteSave("CreateUnit " .. bp .. " 0 " .. math.floor(at.x + view.Left()) .. " " .. math.floor(at.y + view.Top()))
        end
        WaitSeconds(1.5)
        return count(bp)
    end
    GetCamera("WorldCamera"):SnapTo({ p[1] + 20, p[2], p[3] + 10 }, nil, 140)
    WaitSeconds(0.5)
    local tanks = make("uel0201", 40, 4)
    check("the cap of 20 holds tanks back (" .. tanks .. " of 40)", tanks > 5 and tanks < 20, true)
    check("no more of them", make("uel0201", 5, 4), tanks)
    local walls, mass, energy = make("ueb5101", 5, -14), make("ueb1106", 2, -22), make("ueb1105", 2, -30)
    LOG("TEST note: at the full cap: " .. walls .. " walls, " .. mass .. " mass storages, " .. energy .. " energy storages")
    check(free and "walls and storages can still be made" or "and neither walls nor storages", walls .. " " .. mass .. " " .. energy, free and "5 2 2" or "0 0 0")
    check("still no more tanks", make("uel0201", 5, 4), tanks)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
