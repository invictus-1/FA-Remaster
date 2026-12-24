-- Orders given after a saved game was loaded have numbers of their own: none that an order still queued in that game has.
-- Then what a very long queue costs: 400 units asked for at once, and taken away again (as a drag in FAF's queue does).
--   moho64ui [--files plain] --stage setup --session session_ai_cheats.lua --seed 7 --game-lua ui/tests/order_ids.lua --frames 60000
local KEY = "moho64ui_test_order_ids"
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function all(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end end
    SelectUnits(nil)
    return found
end
local function queued(u)  -- (GetCommandQueue gives a factory's rally orders)
    local n = 0
    for _, q in SetCurrentFactoryForQueueDisplay(u) or {} do n = n + q.count end
    ClearCurrentFactoryForQueueDisplay()
    return n
end
local function order(u, bp, count)
    SelectUnits({u})
    WaitSeconds(0.3)
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", bp, count)
end
ForkThread(function()
    WaitSeconds(5)
    local file = GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, "Order Ids", "SaveGame")
    if GetPreference(KEY) ~= "loaded" then
        local army, p, size = GetFocusArmy(), GetArmyAvatars()[1]:GetPosition(), SessionGetScenarioInfo().size
        local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1
        local view = import("/lua/ui/game/worldview.lua").viewLeft
        GetCamera("WorldCamera"):SnapTo({p[1] + sx * 34, p[2], p[3] + sz * 44}, nil, 160)
        WaitSeconds(0.5)
        for i = 0, 1 do
            local s = view:Project({p[1] + sx * (14 + i * 20), p[2], p[3] + sz * 34})
            ConExecuteSave("CreateUnit ueb0101 " .. (army - 1) .. " " .. math.floor(s.x + view.Left()) .. " " .. math.floor(s.y + view.Top()))
        end
        WaitSeconds(2)
        order(all("ueb0101")[1], "uel0201", 12)
        WaitSeconds(1)
        SetPreference(KEY, "loaded")
        InternalSaveGame(file, "Order Ids", function(worked) check("saved", worked, true) end)
        WaitSeconds(2)
        LoadSavedGame(file)
        return
    end
    SetPreference(KEY, "")
    local old, new
    for _, u in all("ueb0101") do if queued(u) > 0 then old = u else new = u end end
    check("the loaded queue is there, and a factory without one", old ~= nil and new ~= nil, true)
    order(new, "uel0106", 12)
    WaitSeconds(1)
    check("the loaded queue is as long as before", queued(old) >= 11, true)
    local was, others = queued(old), queued(new)
    SetCurrentFactoryForQueueDisplay(old)
    DecreaseBuildCountInQueue(1, 3)
    WaitSeconds(1)
    -- (each factory may finish one more in that second)
    local less, others_less = was - queued(old), others - queued(new)
    check("three taken from the loaded queue are gone from it", less == 3 or less == 4, true)
    check("and none from the other factory's", others_less == 0 or others_less == 1, true)
    local clock = rawget(_G, "os") and os.clock or CurrentTime
    local t0 = clock()
    order(new, "uel0201", 400)
    local t1 = clock()
    SetCurrentFactoryForQueueDisplay(new)
    DecreaseBuildCountInQueue(2, 400)
    local t2 = clock()
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0201", 400)
    local t3 = clock()
    LOG(string.format("TEST note 400 orders: %.3f s (with 0.3 s of waiting), taken away %.3f s, given again in the same moment %.3f s", t1 - t0, t2 - t1, t3 - t2))
    WaitSeconds(1)
    local shown = SetCurrentFactoryForQueueDisplay(new)
    check("all are there", shown and shown[2] and shown[2].count, 400)
    ClearCurrentFactoryForQueueDisplay()
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
