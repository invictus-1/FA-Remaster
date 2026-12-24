-- Sub-commanders that guard a building, by right clicks (issue 28; the simulation's half: src/sim/build.cpp, NextRebuild):
-- two of them told to guard an extractor walk up and help with its upgrade, which is then clearly further on than the same
-- upgrade of an extractor nobody guards; and, in a game without FAF (the base game's category REBUILDER), a power
-- generator that is destroyed while they guard it is built again. A launched game with cheats (session_ai_cheats.lua), with
-- FAF and with --files plain; --frames 9000.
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
local function apart(a, b) local x, z = a[1] - b[1], a[3] - b[3] return math.sqrt(x * x + z * z) end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local p = GetArmyAvatars()[1]:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    local function at(dx, dz) return {p[1] + sx * dx, p[2], p[3] + sz * dz} end
    local function screen(q)
        local s = view:Project(q)
        return math.floor(s.x + view.Left()), math.floor(s.y + view.Top())
    end
    cam:SnapTo(at(20, 10), nil, 130)
    WaitSeconds(0.5)
    local function make(bp, q)
        local x, y = screen(q)
        ConExecuteSave("CreateUnit " .. bp .. " 0 " .. x .. " " .. y)
    end
    make("ueb1103", at(20, 5))    -- the extractor that is guarded
    make("ueb1103", at(20, -20))  -- one nobody guards
    make("ueb1101", at(40, 20))   -- a power generator, destroyed later
    make("uel0301", at(5, 25))
    make("uel0301", at(10, 28))
    WaitSeconds(4)
    local mexes, subs, power = made("ueb1103", "STRUCTURE"), made("uel0301", "LAND"), made("ueb1101", "STRUCTURE")
    check("two extractors, two sub-commanders, a generator", table.getn(mexes) .. " " .. table.getn(subs) .. " " .. table.getn(power), "2 2 1")
    if table.getn(mexes) < 2 or table.getn(subs) < 2 or not power[1] then
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    local want = at(20, 5)
    table.sort(mexes, function(a, b) return apart(a:GetPosition(), want) < apart(b:GetPosition(), want) end)
    local mex, alone = mexes[1], mexes[2]
    local function rightClickOn(q)
        local x, y = screen(q)
        moho64ui_MouseMove(x, y)
        WaitSeconds(0.3)
        moho64ui_MouseButton("Right", true, x, y, "")
        moho64ui_MouseButton("Right", false, x, y, "")
        WaitSeconds(0.5)
    end
    local far = apart(subs[1]:GetPosition(), mex:GetPosition())
    SelectUnits(subs)
    rightClickOn(mex:GetPosition())
    for i, s in subs do
        local q = s:GetCommandQueue() or {}
        check("sub-commander " .. i .. " has the guard", q[1] and q[1].type, "Guard")
    end
    WaitSeconds(8)
    LOG(string.format("TEST note: %.1f from the extractor, %.1f after the order", far, apart(subs[1]:GetPosition(), mex:GetPosition())))

    -- both upgrades at the same moment
    SelectUnits({mex, alone})
    IssueBlueprintCommand("UNITCOMMAND_Upgrade", "ueb1202", 1, false)
    WaitSeconds(0.3)
    SelectUnits(nil)
    WaitSeconds(4)
    local a, b = mex:IsDead() and 1 or mex:GetWorkProgress(), alone:GetWorkProgress()
    local helping = 0
    for _, s in subs do if s:GetFocus() then helping = helping + 1 end end
    LOG(string.format("TEST note: after 4 s the guarded one is %.1f %% on, the other %.1f %%; %d of them at work", a * 100, b * 100, helping))
    check("the unguarded upgrade is under way", b > 0.005, true)
    check("the guarded one is at least three times as far", a > 3 * b, true)
    check("both sub-commanders work on it", helping, 2)
    local fast, slow
    for i = 1, 120 do
        WaitSeconds(0.5)
        if not fast and mex:IsDead() then fast = i end
        if alone:IsDead() then slow = i break end
        if fast then break end
    end
    check("the guarded one is done first", fast ~= nil and slow == nil, true)

    local rebuilds = false
    for _, c in subs[1]:GetBlueprint().Categories or {} do rebuilds = rebuilds or c == "REBUILDER" end
    LOG("TEST note: the sub-commander is a REBUILDER: " .. tostring(rebuilds))
    if rebuilds then
        -- the generator: guarded, destroyed, built again
        SelectUnits(subs)
        local place = power[1]:GetPosition()
        place = {place[1], place[2], place[3]}
        rightClickOn(place)
        WaitSeconds(6)
        SimCallback({Func = 'ToggleSelfDestruct', Args = {units = {power[1]:GetEntityId()}, owner = GetFocusArmy()}})
        local gone, again
        for i = 1, 80 do
            WaitSeconds(0.5)
            gone = gone or power[1]:IsDead()
            local now = gone and made("ueb1101", "STRUCTURE") or {}
            if now[1] and not now[1]:IsDead() and now[1]:GetHealth() >= now[1]:GetMaxHealth() then again = now[1] break end
        end
        check("the generator was destroyed", gone, true)
        check("and stands again where it was", again ~= nil and apart(again:GetPosition(), place) < 0.6, true)
    end
    LOG("TEST done: " .. failed .. " failed")
end)
