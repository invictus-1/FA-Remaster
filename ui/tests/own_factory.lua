-- Units with a factory of their own (FAF: EXTERNALFACTORY: Fatboy, Atlantis, Tempest, CZAR, the carriers) selected by themselves,
-- several of a kind and unfinished, with the key actions that go to their factory. FAF's scripts of game version 3841 ask
-- UserUnit:GetFractionComplete() there, which the interface had not: a script error at every such selection.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --session <a game with cheats> --seed 7 --no-world
--            --game-lua ui/tests/own_factory.lua --frames 20000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
-- the simulation's answers ("ORDERS <key> <value>" lines of ui/tests/orders_sim.lua)
local facts = {}
AddConsoleOutputReciever(function(text)
    local _, _, k, v = string.find(text, "^ORDERS (%S+) (.*)$")
    if k then facts[k] = v end
end)
local function ask(fn, arg, key, timeout)
    facts[key] = nil
    ExecLuaInSim(fn, arg)
    local waited = 0
    while facts[key] == nil and waited < timeout do
        WaitSeconds(0.1)
        waited = waited + 0.1
    end
    local _, _, id = string.find(facts[key] or "", "^(%d+)")
    return id and GetUnitById(id), facts[key]
end
ForkThread(function()
    WaitSeconds(5)
    local army, c = GetFocusArmy(), GetArmyAvatars()[1]:GetPosition()
    ExecLuaInSim("dofile", "ui/tests/orders_sim.lua")
    local construction = import("/lua/ui/game/construction.lua")
    local hotbuild, keys = import("/lua/keymap/hotbuild.lua"), import("/lua/keymap/misckeyactions.lua")
    local function try(what, fn)
        local ok, why = pcall(fn)
        check(what, ok or why, true)
    end
    -- the order panel's button of their factory: none on an unfinished one (FAF 3841 on; before it one that does nothing)
    local function button()
        local n = 0
        GetFrame(0):ApplyFunction(function(c) if not IsDestroyed(c) and c._order == 'ExFac' and not c:IsHidden() then n = n + 1 end end)
        return n
    end
    local function select(what, units, before3841)
        SelectUnits(nil)
        WaitSeconds(0.2)
        SelectUnits(units)
        WaitSeconds(0.4)
        local now = GetSelectedUnits()
        check(what .. ": selected", now and table.getn(now), table.getn(units))
        local buttons = button()
        if before3841 then LOG("TEST note: " .. what .. ": factory buttons " .. buttons) else check(what .. ": the factory's button", buttons, units[1]:GetCreator() and 1 or 0) end  -- (a mod's CZAR may have no factory)
        -- (once more by hand: an error of the engine's own call is only a line of the log)
        if now then
            local orders, toggles, build = GetUnitCommandData(now)
            try(what .. ": the construction panel", function() construction.OnSelection(build, now, false) end)
            try(what .. ": hotbuild's factories", function() if hotbuild.TranslateExFacUnits then hotbuild.TranslateExFacUnits(now) end end)
            -- (FAF's own fault before 3841: an unfinished one has no factory yet that the key could reach; the reason for the question)
            local version = tonumber((import("/lua/version.lua").GetVersion())) or 0
            if before3841 and version < 3841 then LOG("TEST note: " .. what .. ": repeat build's key left out, FAF " .. version)
            else try(what .. ": repeat build's key", function() if keys.ToggleRepeatBuild then keys.ToggleRepeatBuild() end end) end
            WaitSeconds(0.2)
        end
    end
    -- (first of all: the finished ones after it take the energy)
    local half, said = ask("OrdersHalfBuilt", {army, c[1], c[3] + 45, "uel0401", "uel0309", 0.002}, "halfbuilt", 90)
    LOG("TEST note: half-built: " .. tostring(said))
    check("a Fatboy is begun", half and half:GetBlueprint().BlueprintId, "uel0401")
    if half then
        local part = half.GetFractionComplete and half:GetFractionComplete()
        check("it is not finished", part and part > 0 and part < 1, true)
        select("the unfinished Fatboy", {half}, true)
    end
    local kinds = {"uel0401", "uaa0310", "uas0303", "urs0303", "xss0303", "ues0401", "uas0401"}
    local pair
    for i, bp in kinds do
        local u = ask("OrdersMake", {army, bp, c[1] - 40 + i * 12, c[3] - 40, "own" .. i}, "own" .. i, 5)
        check(bp .. " is made", u and u:GetBlueprint().BlueprintId, bp)
        if u then
            WaitSeconds(0.3)
            check(bp .. " is finished", u.GetFractionComplete and u:GetFractionComplete(), 1)
            select(bp, {u})
            if i == 1 then pair = u end
        end
    end
    if pair then
        local works = pair:GetCreator()
        IssueBlueprintCommandToUnits({works}, "UNITCOMMAND_BuildFactory", "uel0201", 2)
        WaitSeconds(3)
        check("the Fatboy's factory builds", works:GetWorkProgress() > 0 and works:GetWorkProgress() < 1, true)
        select("a Fatboy with a tank in the build", {pair})
    end
    local second = ask("OrdersMake", {army, "uel0401", c[1] + 30, c[3] + 30, "second"}, "second", 5)
    if pair and second then select("two Fatboys", {pair, second}) end
    SelectUnits(nil)
    -- a unit that is gone: an error as its neighbours' (GetHealth), not a number
    if second and second.GetFractionComplete then
        ExecLuaInSim("OrdersKill", "second")
        WaitSeconds(8)
        check("gone: as GetHealth", pcall(second.GetFractionComplete, second), (pcall(second.GetHealth, second)))
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
