-- Units spawned for the player's own army after his defeat take orders (Chris's big test, 2026-12-29: "I can't move any
-- units I spawn after death"). Watch after Defeat frees the view over the whole map: no focus army, so nothing could be
-- selected. In a game with cheats on the spawner's units for the defeated army give the player that army back
-- (ui/data/hook/lua/ui/game/gameresult.lua, RemasterSpawnedFor), once a defeat. With FAF the window places its units
-- through the build mode, without FAF by the console's CreateUnit: the same test runs with either (--files plain).
-- Run it as a launched game of three armies, each for itself, cheats on, with --frames 9000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function upvalue(fn, name)
    for i = 1, 200 do
        local n, v = debug.getupvalue(fn, i)
        if not n then return nil end
        if n == name then return v end
    end
end
local function waitFor(what, seconds)
    local waited = 0
    while not what() and waited < seconds do
        WaitSeconds(0.5)
        waited = waited + 0.5
    end
end
ForkThread(function()
    WaitSeconds(8)
    local own = GetFocusArmy()
    local commandmode = import("/lua/ui/game/commandmode.lua")
    local watching = import("/lua/ui/game/gameresult.lua").RemasterWatchAfterDefeat
    check("the game has cheats on", (SessionGetScenarioInfo().Options or {}).CheatsEnabled, "true")
    local cdr = GetArmyAvatars()[1]
    local p = cdr:GetPosition()
    local spot = {p[1] + 12, p[2], p[3] + 12}
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    GetCamera("WorldCamera"):SnapTo(spot, {0, 1.4, 0}, 110)
    WaitSeconds(0.5)
    SelectUnits({cdr})
    SimCallback({Func = 'ToggleSelfDestruct', Args = {owner = own, noDelay = true, units = {cdr:GetEntityId()}}}, true)
    waitFor(function() return IsDestroyed(cdr) or cdr:IsDead() end, 6)
    if not (IsDestroyed(cdr) or cdr:IsDead()) then ConExecute("DestroySelectedUnits") end
    waitFor(function() return watching.state == 'watching' end, 40)
    check("after the defeat the view is free over the whole map", watching.state .. " " .. GetFocusArmy(), "watching -1")
    check("the game goes on for the others", SessionIsGameOver(), false)
    WaitSeconds(25)  -- (the army's units are destroyed 10 seconds after the defeat, without FAF 20, new ones too)

    -- the spawner's window, first opened now: it makes units for the player's army, not for none
    local createunit = import("/lua/ui/dialogs/createunit.lua")
    local maker = createunit.CreateDialog
    check("the spawner's window has the defeated army chosen", upvalue(maker, 'currentArmy'), own)

    local faf = createunit.SearchInUnit and true or false
    local function spawn(army, at)
        local s = view:Project(at)
        if faf then
            commandmode.StartCommandMode("build", {cheat = true, name = "uel0201", army = army, count = 3, vet = 0, yaw = 0, rand = 0})
            WaitSeconds(0.2)
            moho64ui_MouseMove(s.x, s.y)
            WaitSeconds(0.2)
            moho64ui_MouseButton("Left", true, s.x, s.y)
            moho64ui_MouseButton("Left", false, s.x, s.y)
            WaitSeconds(0.5)
            commandmode.EndCommandMode(true)
        else
            getfenv(maker).ConExecuteSave("CreateUnit uel0201 " .. (army - 1) .. " " .. s.x .. " " .. s.y)
        end
        WaitSeconds(1.5)
    end
    local other
    for index, army in GetArmiesTable().armiesTable do
        if index ~= own and not army.civilian then other = index end
    end
    spawn(other, {spot[1] + 20, spot[2], spot[3] + 20})
    check("units for another army leave the view free", watching.state .. " " .. GetFocusArmy(), "watching -1")
    spawn(own, spot)
    check("units for his own army give the player that army back", watching.state .. " " .. GetFocusArmy(), "commanding " .. own)
    local display = import("/lua/ui/game/tabs.lua").controls.modeDisplay
    if faf then check("and the defeat's Score button is still up", display and not IsDestroyed(display) and true or false, true) end

    UISelectionByCategory("LAND", false, false, false, false)
    local tanks = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == "uel0201" then table.insert(tanks, u) end
    end
    check("they can be selected", table.getn(tanks) > 0, true)
    if tanks[1] then
        local from = tanks[1]:GetPosition()
        local x, z = from[1], from[3]
        local at = view:Project({x + 25, from[2], z})
        moho64ui_MouseMove(at.x, at.y)
        WaitSeconds(0.2)
        moho64ui_MouseButton("Right", true, at.x, at.y)
        moho64ui_MouseButton("Right", false, at.x, at.y)
        WaitSeconds(6)
        local to = not IsDestroyed(tanks[1]) and tanks[1]:GetPosition() or from
        LOG(string.format("TEST note: the first tank went from %.0f,%.0f to %.0f,%.0f", x, z, to[1], to[3]))
        check("and they go where they are sent", to[1] > x + 4, true)
    end

    -- who goes back to the free view by himself keeps it
    ConExecute("SetFocusArmy -1")
    WaitSeconds(1)
    check("the free view may be asked for again", GetFocusArmy(), -1)
    spawn(own, {spot[1] - 20, spot[2], spot[3] - 10})
    check("and more units leave it then", GetFocusArmy(), -1)
    LOG("TEST done: " .. failed .. " failed")
end)
