-- The lists at the screen's edge and the drag that lays a row of buildings, as the original sorts and limits them (READ
-- 2026-12-24: UserUnit's constructor 0x8bf7a7, its Tick 0x8c0b01, the build drag 0x8230a0): a commander is an avatar and
-- no idle engineer; the Cybran build drone (UNTARGETABLE) is no idle engineer; an engineer on board a transport is not
-- idle, nor is one given an order this moment; a Fatboy is no idle factory (not a STRUCTURE); and only a kind of the category DRAGBUILD is laid in a row, of any other one stands at the press.
-- A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 5000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function ids(list)
    local t = {}
    for _, u in list or {} do table.insert(t, u:GetBlueprint().BlueprintId) end
    table.sort(t)
    return table.concat(t, " ")
end
local function made(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function kind(bp, category)
    for _, c in __blueprints[bp] and __blueprints[bp].Categories or {} do if c == category then return true end end
    return false
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local cdr = GetArmyAvatars()[1]
    local p = cdr:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    local function at(dx, dz) return {p[1] + sx * dx, p[2], p[3] + sz * dz} end
    local function screen(q)
        local s = view:Project(q)
        return math.floor(s.x + view.Left()), math.floor(s.y + view.Top())
    end
    cam:SnapTo(at(20, 10), nil, 110)
    WaitSeconds(0.5)
    local function make(bp, q)
        local x, y = screen(q)
        ConExecuteSave("CreateUnit " .. bp .. " 0 " .. x .. " " .. y)
    end

    check("one avatar, the commander", ids(GetArmyAvatars()), cdr:GetBlueprint().BlueprintId)
    check("he is of the category ENGINEER too", EntityCategoryContains(categories.ENGINEER, cdr), true)
    check("and has nothing to do", cdr:IsIdle(), true)
    check("but is no idle engineer", ids(GetIdleEngineers()), "")

    make("uel0105", at(12, 22))
    make("ura0001", at(20, 26))
    make("uea0107", at(24, 18))
    make("ueb0101", at(38, 8))
    make("uel0401", at(-8, 24))
    WaitSeconds(4)
    check("the drone is of the category ENGINEER", kind("ura0001", "ENGINEER"), true)
    check("the engineer is idle, the drone not in the list", ids(GetIdleEngineers()), "uel0105")
    check("a Fatboy is made", table.getn(made("uel0401")), 1)
    check("the factory is idle, the Fatboy not in the list", ids(GetIdleFactories()), "ueb0101")

    -- on board: with nothing in his queue, but not idle
    local engineer, transport = made("uel0105")[1], made("uea0107")[1]
    SelectUnits({engineer})
    local x, y = screen(transport:GetPosition())
    moho64ui_MouseMove(x, y)
    WaitSeconds(0.3)
    moho64ui_MouseButton("Right", true, x, y, "")
    moho64ui_MouseButton("Right", false, x, y, "")
    check("told to get on board: at once not idle any more", engineer:IsIdle(), false)
    check("his queue says the same", table.getn(engineer:GetCommandQueue() or {}), 1)
    SelectUnits(nil)
    local waited = 0
    while table.getn(GetAttachedUnitsList({transport}) or {}) < 1 and waited < 30 do
        WaitSeconds(0.5)
        waited = waited + 0.5
    end
    WaitSeconds(1.5)
    check("the engineer is on board, his queue empty", table.getn(GetAttachedUnitsList({transport}) or {}) .. " " .. table.getn(engineer:GetCommandQueue() or {}), "1 0")
    check("he is not idle there", engineer:IsIdle(), false)
    check("nor in the list", ids(GetIdleEngineers()), "")

    -- the drag: 14 places along, with a T3 engineer
    make("uel0309", at(4, 17))
    make("ual0309", at(4, 21))
    WaitSeconds(2)
    local builder, other = made("uel0309")[1], made("ual0309")[1]
    check("two T3 engineers", builder ~= nil and other ~= nil, true)
    local CM = import("/lua/ui/game/commandmode.lua")
    local function row(bp, z)
        cam:SnapTo(at(17, z), nil, 60)
        WaitSeconds(0.5)
        SelectUnits({builder})
        IssueCommand("UNITCOMMAND_Stop")
        WaitSeconds(0.5)
        SelectUnits({builder})
        CM.StartCommandMode("build", {name = bp})
        local ax, ay = screen(at(10, z))
        local bx, by = screen(at(24, z))
        moho64ui_MouseMove(ax, ay)
        WaitSeconds(0.2)
        local from = GetMouseWorldPos()
        moho64ui_MouseButton("Left", true, ax, ay)
        WaitSeconds(0.2)
        moho64ui_MouseMove(bx, by)
        WaitSeconds(0.2)
        moho64ui_MouseButton("Left", false, bx, by)
        WaitSeconds(0.6)
        local sites = {}
        for _, o in builder:GetCommandQueue() or {} do
            if o.type == "BuildMobile" then table.insert(sites, o.position) end
        end
        CM.EndCommandMode(true)
        return sites, from
    end
    local single
    for _, bp in {"ueb3101", "xab3301"} do  -- (FAF's radar; in the base game the Eye of Rhianne)
        if not single and __blueprints[bp] and not kind(bp, "DRAGBUILD") and kind(bp, "BUILTBYTIER3ENGINEER") then single = bp end
    end
    LOG("TEST note: the kind without DRAGBUILD is " .. tostring(single))
    check("generators are of DRAGBUILD", kind("ueb1101", "DRAGBUILD"), true)
    local s = row("ueb1101", 14)
    check("a drag lays a row of generators", table.getn(s) >= 5, true)
    check("a kind that is not", single ~= nil, true)
    if single then
        if single == "xab3301" then builder = other end
        local sites, from = row(single, 20)
        check("a drag with " .. single .. " places one", table.getn(sites), 1)
        if sites[1] then
            check("where the button went down", math.abs(sites[1][1] - from[1]) < 2 and math.abs(sites[1][3] - from[3]) < 2, true)
        end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
