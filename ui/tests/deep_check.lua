-- What the deep check of 2026-12-24 found (before the first release), each by the player's own ways:
-- 1. a factory's queue made shorter faster than the simulation answers: several clicks in one frame, and in a paused
--    game (the original keeps the change with its copy of the order, 0x8b49d0 / 0x8b4220; ours sent each click for the
--    order the first had emptied, and the others were lost);
-- 2. a right press on a unit that is gone at the release: the order without a unit (HandleEvent 0x81fcd0), never a move
--    in an attack's place;
-- 3. a module of a mod's that lacks a function the program calls: the program goes on;
-- 4. a control put under itself, a camera sent to infinity: refused, no endless loop.
-- A launched game with cheats (session_ai_cheats.lua); --frames 9000.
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
    UISelectionByCategory(category or "ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function total(queue)
    local n = 0
    for _, e in queue or {} do n = n + e.count end
    return n
end
local function byte(s, at) return string.byte(s, at) or 0 end
local function u32(s, at) return byte(s, at) + byte(s, at + 1) * 256 + byte(s, at + 2) * 65536 + byte(s, at + 3) * 16777216 end
-- the orders sent since the last look: type and the target's kind (0 none, 1 a unit, 2 a place)
local function sent()
    local out = {}
    for _, m in moho64ui_SentMessages() do
        if m.type == 12 then
            local at = 1 + 4 + 4 * u32(m.payload, 1) + 4 + 4
            table.insert(out, byte(m.payload, at) .. ":" .. byte(m.payload, at + 1 + 4))
        end
    end
    return table.concat(out, " ")
end

ForkThread(function()
    WaitSeconds(6)
    local army = GetFocusArmy()
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local p = GetArmyAvatars()[1]:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    local function screen(at)
        local s = view:Project(at)
        return math.floor(s.x + view.Left()), math.floor(s.y + view.Top())
    end
    local function place(dx, dz) return {p[1] + sx * dx, p[2], p[3] + sz * dz} end
    local function spawn(bp, ofArmy, dx, dz)
        SimCallback({Func = "CheatSpawnUnit", Args = {army = ofArmy, pos = place(dx, dz), bpId = bp, count = 1, yaw = 0}})
    end
    GetCamera("WorldCamera"):SnapTo(place(24, 22), nil, 160)
    spawn("ueb0101", army, 14, 34)
    spawn("uel0201", army, 20, 12)
    spawn("uel0201", army, 30, 12)
    WaitSeconds(3)

    -- 1. the queue
    local factory = made("ueb0101", "FACTORY")[1]
    check("the factory is made", factory ~= nil, true)
    SetPaused({factory}, true)
    SelectUnits({factory})
    WaitSeconds(0.5)
    local function queue() return total(SetCurrentFactoryForQueueDisplay(factory)) end
    local function give(n)
        for i = 1, n do IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0201", 1) end
    end
    give(6)
    WaitSeconds(1)
    check("six orders of one", queue(), 6)
    DecreaseBuildCountInQueue(1, 1)
    DecreaseBuildCountInQueue(1, 1)
    check("two clicks in one frame: both show at once", queue(), 4)
    WaitSeconds(1)
    check("and both were carried out", queue(), 4)
    SessionRequestPause()
    WaitSeconds(1)
    check("the game is paused", SessionIsPaused(), true)
    for i = 1, 3 do
        DecreaseBuildCountInQueue(1, 1)
        WaitSeconds(0.2)
    end
    check("three clicks in the pause show", queue(), 1)
    IncreaseBuildCountInQueue(1, 5)
    WaitSeconds(0.2)
    check("five more in the pause show", queue(), 6)
    SessionResume()
    WaitSeconds(1.5)
    check("the game goes on", SessionIsPaused(), false)
    check("and the simulation has the same count", queue(), 6)
    DecreaseBuildCountInQueue(1, 6)
    check("all of them taken: none shown", queue(), 0)
    WaitSeconds(1)
    check("none left", queue(), 0)
    ClearCurrentFactoryForQueueDisplay()

    -- 2. the unit under the press is gone at the release
    local tanks = made("uel0201")
    check("two tanks", table.getn(tanks), 2)
    local a, b = tanks[1], tanks[2]
    local function pressOn(unit, away)
        SelectUnits({a})
        local x, y = screen(unit:GetPosition())
        moho64ui_MouseMove(x, y)
        WaitSeconds(0.3)
        sent()
        moho64ui_MouseButton("Right", true, x, y)
        away()
        local waited = 0
        while not unit:IsDead() and waited < 100 do
            WaitSeconds(0)
            waited = waited + 1
        end
        check("the unit is gone while the button is down", unit:IsDead(), true)
        SelectUnits({a})
        sent()
        moho64ui_MouseButton("Right", false, x, y)
        WaitSeconds(0.5)
        return sent()
    end
    -- (UNITCOMMAND Guard is 15, Attack 10, Move 2: the engine's CommandType)
    check("a guard's unit gone: a guard of the place", pressOn(b, function()
        SelectUnits({b})
        ConExecute("DestroySelectedUnits")
    end), "15:2")
    local other = army == 1 and 2 or 1
    spawn("uel0201", other, 26, 20)
    WaitSeconds(1)
    ConExecute("SetFocusArmy " .. other - 1)
    WaitSeconds(0.5)
    local enemy = made("uel0201")[1]
    ConExecute("SetFocusArmy " .. army - 1)
    WaitSeconds(0.5)
    check("an enemy", enemy ~= nil, true)
    check("an attack's unit gone: an attack on the ground there", pressOn(enemy, function()
        ConExecute("SetFocusArmy " .. other - 1)
        WaitSeconds(0.2)  -- (less than the half second after which a press is a held one)
        SelectUnits({enemy})
        ConExecute("DestroySelectedUnits")
        WaitSeconds(0.2)
        ConExecute("SetFocusArmy " .. army - 1)
        for i = 1, 100 do  -- (taken at a beat's end: until then the tank selected next is another army's)
            if GetFocusArmy() == army then break end
            WaitSeconds(0)
        end
    end), "10:2")

    -- 3. modules that lack what the program asks them for
    for _, case in {{"/lua/ui/game/commandmode.lua", "GetCommandMode"}, {"/lua/ui/game/commandmode.lua", "OnCommandIssued"},
                    {"/lua/ui/game/gamemain.lua", "OnSelectionChanged"}, {"/lua/ui/game/gamemain.lua", "OnQueueChanged"}} do
        local module, name = import(case[1]), case[2]
        local kept = module[name]
        module[name] = nil
        local x, y = screen(place(34, 26))
        for i = 1, 5 do
            moho64ui_MouseMove(x + i * 9, y)
            SelectUnits(i == 3 and {factory} or {a})
            if i == 3 then give(1) end
            WaitSeconds(0.1)
        end
        moho64ui_MouseButton("Right", true, x, y)
        moho64ui_MouseButton("Right", false, x, y)
        WaitSeconds(0.3)
        module[name] = kept
        check("the program goes on without " .. name, module[name] == kept, true)
    end

    -- 4. no endless loops
    local Group = import("/lua/maui/group.lua").Group
    local above = Group(GetFrame(0))
    local below = Group(above)
    pcall(function() above:SetParent(above) end)
    check("a control under itself: it stays where it was", above:GetParent() == GetFrame(0), true)
    pcall(function() above:SetParent(below) end)
    check("nor under its own child", above:GetParent() == GetFrame(0), true)
    below:SetParent(GetFrame(0))
    check("another place is taken as ever", below:GetParent() == GetFrame(0), true)
    below:Destroy()
    above:Destroy()
    local camera = GetCamera("WorldCamera")
    local huge = 1e30 * 1e30
    for _, heading in {huge, -huge, huge - huge, 1e30} do
        pcall(function() camera:SnapTo(place(24, 22), {heading, 1.2, 0}, 160) end)
        WaitSeconds(0.1)
        pcall(function() camera:MoveTo(place(24, 22), {heading, 1.2, 0}, 160, 0.1) end)
        WaitSeconds(0.2)
    end
    pcall(function() camera:SnapTo({huge, huge - huge, 5}, nil, 160) end)
    WaitSeconds(0.2)
    camera:SnapTo(place(24, 22), nil, 160)
    WaitSeconds(0.3)
    local at = camera:SaveSettings().Focus
    check("the camera stands at a real place", at[1] > 0 and at[1] < size[1], true)

    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
