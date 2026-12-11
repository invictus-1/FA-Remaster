-- What the unit panel is told of a unit that shoots: its target, with the target's health (GetRolloverInfo's `focus`
-- from UserUnit+0x218, FA exe 0x8429eb; ui request 92), and the names the simulation gives units (request 87: FAF's
-- script names each commander after its player). Run it like attackmove.lua, with --frames 3000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function made(bp, category)
    UISelectionByCategory(category, false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function over(u)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local s = view:Project(u:GetPosition())
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.1)
    return GetRolloverInfo() or {}
end

ForkThread(function()
    WaitSeconds(8)
    local acu = GetArmyAvatars()[1]
    local p = acu:GetPosition()
    local army = GetFocusArmy()
    local armies = GetArmiesTable().armiesTable
    check("the commander carries its player's name", acu:GetCustomName(), armies[army].nickname)
    local enemy = GetUnitById("1048576")
    check("and the other commander its own", enemy and enemy:GetCustomName(), armies[2].nickname)

    local spot = {p[1] - 12, p[2], p[3]}  -- (the flat ground by the commander: 25 further the gun stood in a dip and had no shot)
    local function spawn(whose, bp, at)
        SimCallback({Func = "CheatSpawnUnit", Args = {army = whose, pos = at, bpId = bp, count = 1, yaw = 0}})
    end
    spawn(army, "ueb2101", spot)  -- (a T1 point defence)
    WaitSeconds(2)
    local gun = made("ueb2101", "STRUCTURE")[1]
    check("a point defence stands there", gun ~= nil, true)
    if gun then
        GetCamera("WorldCamera"):SnapTo(gun:GetPosition(), nil, 80)
        WaitSeconds(0.3)
        local info = over(gun)
        check("with nothing to shoot at no focus is told", tostring(info.userUnit == gun) .. " " .. tostring(info.focus), "true nil")
        spawn(2, "uel0309", {spot[1], spot[2], spot[3] + 10})  -- (a T3 engineer of the enemy's: it does not shoot back and takes a few hits)
        local seen
        for i = 1, 80 do
            WaitSeconds(0.1)
            info = over(gun)
            if info.focus then seen = info.focus break end
        end
        check("shooting, the panel is told its target", seen and seen.blueprintId, "uel0309")
        check("with its health", seen and seen.health and seen.maxHealth and seen.health > 0 and seen.health <= seen.maxHealth, true)
        local before = seen and seen.health or 0
        local now
        for i = 1, 100 do  -- (the gun turns to it first)
            info = over(gun)
            if not info.focus then break end
            now = info.focus.health
            if now < before then break end
        end
        LOG("TEST note the target's health: " .. before .. ", then " .. tostring(now) .. ", target still told: " .. tostring(info.focus ~= nil))
        check("which goes down", now and now < before, true)
    end
    LOG("TEST done: " .. failed .. " failed")
end)
