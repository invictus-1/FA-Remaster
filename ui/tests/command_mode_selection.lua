-- Another selection ends the command mode (an order's button pressed, a building in the player's hand), as the
-- original's does: CWldSession::SetSelection 0x896140, when something was added or removed (0x89638d), calls
-- IUIManager::UI_EndCommandMode (0x8964d1 -> 0x83e080: commandmode.EndCommandMode(false)) after it has told the script
-- of the selection. Before 2026-12-14 ours did not: an order's button pressed and then the selection dropped left the
-- mode on, and every left click and box after it selected nothing (found by the timing run of 2026-12-13: a double
-- click whose second press came down on the order panel). Checked, with two tanks:
-- - nothing selected, another unit selected, a unit added, the key for all units: the mode is over, and the script
--   heard "not cancelled", once;
-- - the same selection set again: the mode stays; while FAF's scripts ask for it (SetIgnoreSelection): it stays;
-- - the fault itself: an order's mode, the selection dropped, then a click on a unit and a box select, and no order
--   goes out;
-- - a unit of the selection dies while another stays: FAF's script brings the mode back (gamemain.lua), and a row of
--   buildings being drawn with the button held is still placed; the last one dies: the mode is over;
-- - Shift held: a second building is placed by the same mode; a control group called: the mode is over;
-- - the selected unit is loaded by a transport (UserUnit::DeselectFromSessionSelection 0x8c06a0): the mode is over.
-- - a selected radar's upgrade made (the UserUnit's destructor 0x8bf9b0; the engine's UpgradeHandOvers, ui request 98):
--   the T2 radar takes its place in the selection and its control group, and the mode is over; an unselected radar's
--   group keeps nothing, as the original's.
-- Run it like orderlines.lua (a launched game with CheatsEnabled = "true", session_ai_cheats.lua), --frames 6000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function made(bp)
    UISelectionByCategory("LAND", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function selected() return table.getn(GetSelectedUnits() or {}) end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local CM = import("/lua/ui/game/commandmode.lua")
    local gamemain = import("/lua/ui/game/gamemain.lua")
    local p = GetArmyAvatars()[1]:GetPosition()
    local spot = {p[1] + 20, p[2], p[3] + 20}
    for _, dx in {0, 8} do
        SimCallback({Func = "CheatSpawnUnit", Args = {army = GetFocusArmy(), pos = {spot[1] + dx, spot[2], spot[3]}, bpId = "uel0201", count = 1, yaw = 0}})
    end
    WaitSeconds(2)
    local tanks = made("uel0201")
    check("two tanks are made", table.getn(tanks), 2)
    if table.getn(tanks) ~= 2 then
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    local a, b = unpack(tanks)
    GetCamera("WorldCamera"):SnapTo(spot, nil, 60)
    WaitSeconds(0.5)

    -- how a mode ended, as the script hears it: "cancelled" or "not cancelled" each time
    local ends = {}
    CM.AddEndBehavior(function(mode, data)
        if mode then table.insert(ends, data.isCancel and "cancelled" or "not cancelled") end
    end, "command_mode_selection")
    local function mode()
        local m = CM.GetCommandMode()
        return m[1] and tostring(m[1]) .. " " .. tostring(m[2].name) or "none"
    end
    local attack = "order RULEUCC_Attack"
    local function start()
        CM.StartCommandMode("order", {name = "RULEUCC_Attack"})
        ends = {}
    end
    local function heard() return table.concat(ends, ", ") end

    SelectUnits({a})
    start()
    check("the order's mode is on", mode(), attack)
    SelectUnits({a})
    check("the same selection again: it stays", mode(), attack)
    SelectUnits(nil)
    check("nothing selected: it is over", mode(), "none")
    check("the script heard so once, not cancelled", heard(), "not cancelled")

    SelectUnits({a})
    start()
    SelectUnits({b})
    check("another unit selected: it is over", mode() .. ", " .. heard(), "none, not cancelled")
    start()
    AddSelectUnits({a})
    check("a unit added: it is over", mode() .. ", " .. heard(), "none, not cancelled")
    SelectUnits({a})
    CM.StartCommandMode("build", {name = "ueb1101"})
    ends = {}
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    check("a building in hand, then all units by the key: it is over", mode() .. ", " .. heard(), "none, not cancelled")

    SelectUnits({a})
    start()
    gamemain.SetIgnoreSelection(true)
    SelectUnits({b})
    SelectUnits({a})
    gamemain.SetIgnoreSelection(false)
    check("while FAF's scripts change the selection for themselves it stays", mode(), attack)
    CM.EndCommandMode(true)

    -- the fault: the mode on, the selection dropped, then the mouse
    SelectUnits({a})
    start()
    SelectUnits(nil)
    WaitSeconds(0.3)
    local s = view:Project(b:GetPosition())
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.3)
    moho64ui_SentMessages()
    moho64ui_MouseButton("Left", true, s.x, s.y)
    moho64ui_MouseButton("Left", false, s.x, s.y)
    WaitSeconds(0.3)
    local got = GetSelectedUnits() or {}
    check("a click on a unit selects it", table.getn(got) == 1 and got[1] == b, true)
    SelectUnits({a})
    start()
    SelectUnits(nil)
    WaitSeconds(0.3)
    local m = view:Project(spot)
    local x0, y0, x1, y1 = m.x - 120, m.y - 120, m.x + 320, m.y + 120
    moho64ui_MouseMove(x0, y0)
    moho64ui_MouseButton("Left", true, x0, y0)
    for i = 1, 8 do
        WaitFrames(1)
        moho64ui_MouseMove(x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8)
    end
    WaitFrames(2)
    moho64ui_MouseButton("Left", false, x1, y1)
    WaitSeconds(0.3)
    check("a box over the two selects", selected() >= 2, true)
    local orders = 0
    for _, message in moho64ui_SentMessages() do
        if message.type == 12 then orders = orders + 1 end
    end
    check("and no order went out", orders, 0)

    -- one of the two dies while the mode is on
    SelectUnits({a})
    ConExecute("KillSelectedUnits")
    SelectUnits({a, b})
    start()
    local waited = 0
    while selected() ~= 1 and waited < 50 do
        WaitSeconds(0.1)
        waited = waited + 1
    end
    WaitSeconds(0.3)
    local left = GetSelectedUnits() or {}
    check("one of the two selected died, the other stays selected", table.getn(left) == 1 and left[1] == b, true)
    check("the mode was ended and FAF's script brought it back", mode() .. ", " .. heard(), attack .. ", not cancelled")
    CM.EndCommandMode(true)

    -- Shift: one mode, two buildings; then a control group
    local cdr = GetArmyAvatars()[1]
    local function types(u)
        local list = {}
        for _, order in u:GetCommandQueue() or {} do table.insert(list, order.type) end
        return table.concat(list, " ")
    end
    local function press(at, mods)
        local s = view:Project(at)
        moho64ui_MouseMove(s.x, s.y)
        WaitSeconds(0.3)
        moho64ui_MouseButton("Left", true, s.x, s.y, mods)
        moho64ui_MouseButton("Left", false, s.x, s.y, mods)
        WaitSeconds(0.3)
    end
    SelectUnits({b})
    ConExecute("UI_MakeSelectionSet 7")
    SelectUnits({cdr})
    local building = "build ueb1101"
    CM.StartCommandMode("build", {name = "ueb1101"})
    moho64ui_Key(306, "Shift", "down")
    -- (a single click 2 to the side of the place and 12 ahead never places one, with or without this change: the
    -- ground there does not take it; the row below starts there and is placed from its next piece on)
    press({spot[1] + 12, spot[2], spot[3] + 12}, "Shift")
    press({spot[1] + 22, spot[2], spot[3] + 12}, "Shift")
    check("Shift: two buildings placed one after the other, the mode still on", types(cdr) .. ", " .. mode(), "BuildMobile BuildMobile, " .. building)
    ends = {}
    import("/lua/ui/game/selection.lua").ApplySelectionSet("7")
    local group = GetSelectedUnits() or {}
    check("a control group called: its unit is selected", table.getn(group) == 1 and group[1] == b, true)
    check("and the mode is over", mode() .. ", " .. heard(), "none, not cancelled")
    moho64ui_Key(306, "", "up")
    SelectUnits({cdr})
    IssueCommand("UNITCOMMAND_Stop")
    WaitSeconds(0.5)

    local function engineerMade()
        SimCallback({Func = "CheatSpawnUnit", Args = {army = GetFocusArmy(), pos = {spot[1] - 6, spot[2], spot[3]}, bpId = "uel0105", count = 1, yaw = 0}})
        WaitSeconds(2)
        local engineer = made("uel0105")[1]
        check("an engineer is made", engineer ~= nil, true)
        return engineer
    end
    -- a builder of two dies while a building is in the hand: it stays there, and the next click places it
    local engineer = engineerMade()
    if engineer then
        SelectUnits({engineer})
        ConExecute("KillSelectedUnits")
        SelectUnits({cdr, engineer})
        CM.StartCommandMode("build", {name = "ueb1101"})
        ends = {}
        waited = 0
        while selected() ~= 1 and waited < 50 do
            WaitSeconds(0.1)
            waited = waited + 1
        end
        WaitSeconds(0.3)
        check("the engineer died, the building is still in the commander's hand", selected() .. ", " .. mode() .. ", " .. heard(), "1, " .. building .. ", not cancelled")
        press({spot[1] + 12, spot[2], spot[3] + 6})
        check("and a click places it", types(cdr), "BuildMobile")
        CM.EndCommandMode(true)
        SelectUnits({cdr})
        IssueCommand("UNITCOMMAND_Stop")
        WaitSeconds(0.5)
    end
    -- the same while a row is being drawn with the button held
    engineer = engineerMade()
    if engineer then
        SelectUnits({engineer})
        ConExecute("KillSelectedUnits")
        SelectUnits({cdr, engineer})
        CM.StartCommandMode("build", {name = "ueb1101"})
        local from, to = view:Project({spot[1] + 2, spot[2], spot[3] + 12}), view:Project({spot[1] + 16, spot[2], spot[3] + 12})
        moho64ui_MouseMove(from.x, from.y)
        moho64ui_MouseButton("Left", true, from.x, from.y)
        waited = 0
        while selected() ~= 1 and waited < 50 do
            WaitSeconds(0.1)
            waited = waited + 1
        end
        for i = 1, 8 do
            moho64ui_MouseMove(from.x + (to.x - from.x) * i / 8, from.y + (to.y - from.y) * i / 8)
            WaitFrames(1)
        end
        check("the engineer died while the button was held, the building is in hand again", selected() .. ", " .. mode(), "1, " .. building)
        moho64ui_MouseButton("Left", false, to.x, to.y)
        WaitSeconds(0.5)
        check("the row is placed", table.getn(cdr:GetCommandQueue() or {}) >= 2, true)
        CM.EndCommandMode(true)
        SelectUnits({cdr})
        IssueCommand("UNITCOMMAND_Stop")
    end

    -- the only selected unit is loaded by a transport
    SimCallback({Func = "CheatSpawnUnit", Args = {army = GetFocusArmy(), pos = {spot[1] + 16, spot[2], spot[3]}, bpId = "uea0107", count = 1, yaw = 0}})
    WaitSeconds(2)
    UISelectionByCategory("TRANSPORTATION", false, false, false, false)
    local transport = (GetSelectedUnits() or {})[1]
    check("a transport is made", transport ~= nil, true)
    if transport then
        SelectUnits({b})
        local s = view:Project(transport:GetPosition())
        moho64ui_MouseMove(s.x, s.y)
        WaitSeconds(0.3)
        moho64ui_MouseButton("Right", true, s.x, s.y)
        moho64ui_MouseButton("Right", false, s.x, s.y)
        WaitSeconds(0.1)
        start()
        waited = 0
        while table.getn(GetAttachedUnitsList({transport})) < 1 and waited < 400 do
            WaitSeconds(0.1)
            waited = waited + 1
        end
        WaitSeconds(0.2)
        check("the tank is on board and no longer selected", table.getn(GetAttachedUnitsList({transport})) .. ", " .. selected(), "1, 0")
        check("and the mode is over", mode() .. ", " .. heard(), "none, not cancelled")
    end
    SimCallback({Func = "CheatSpawnUnit", Args = {army = GetFocusArmy(), pos = {spot[1], spot[2], spot[3] - 8}, bpId = "uel0201", count = 1, yaw = 0}})
    WaitSeconds(2)
    UISelectionByCategory("uel0201", false, false, false, false)
    check("one more tank is selected", selected(), 1)
    ConExecute("KillSelectedUnits")
    start()
    waited = 0
    while selected() ~= 0 and waited < 50 do
        WaitSeconds(0.1)
        waited = waited + 1
    end
    WaitSeconds(0.3)
    check("the last selected unit died: the mode is over", selected() .. ", " .. mode(), "0, none")
    SelectUnits(nil)

    -- a selected radar's upgrade made: the T2 radar takes its place in the selection and its control group, and the mode
    -- is over (the UserUnit's destructor 0x8bf9b0); an unselected one's control group keeps nothing (the original's
    -- hands over only a selected unit's; FAF's AddUnitToSelectionSet always lets a structure in)
    local cms = {}
    AddConsoleOutputReciever(function(text)
        local _, _, a1, a2 = string.find(text, "^CMS radars (%S+) (%S+)")
        if a1 then cms.radars = {a1, a2} end
    end)
    ExecLuaInSim("dofile", "ui/tests/command_mode_selection_sim.lua")
    ExecLuaInSim("CmsRadars", {spot[1], spot[3], GetFocusArmy()})
    waited = 0
    while not cms.radars and waited < 50 do
        WaitSeconds(0.1)
        waited = waited + 1
    end
    WaitSeconds(0.5)
    local r1 = cms.radars and GetUnitById(cms.radars[1])
    local r2 = cms.radars and GetUnitById(cms.radars[2])
    check("two radars are made", r1 ~= nil and r2 ~= nil, true)
    if r1 and r2 then
        local SEL = import("/lua/ui/game/selection.lua")
        SelectUnits({r2})
        SEL.AddCurrentSelectionSet("6")
        SelectUnits({r1, cdr})
        SEL.AddCurrentSelectionSet("5")
        start()
        local function names()
            local t = {}
            for _, u in GetSelectedUnits() or {} do table.insert(t, u:GetBlueprint().BlueprintId) end
            table.sort(t)
            return table.concat(t, " ")
        end
        ExecLuaInSim("CmsUpgrade", 1)
        ExecLuaInSim("CmsUpgrade", 2)
        waited = 0
        while not string.find(names(), "ueb3201") and waited < 150 do
            WaitSeconds(0.1)
            waited = waited + 1
        end
        WaitSeconds(0.3)
        check("the radar's upgrade made: the T2 radar is selected in its place", names(), "ueb3201 uel0001")
        check("and the mode is over", mode() .. ", " .. heard(), "none, not cancelled")
        local t2
        for _, u in GetSelectedUnits() or {} do
            if u:GetBlueprint().BlueprintId == "ueb3201" then t2 = u end
        end
        check("the T2 radar has the old one's control group", t2 and t2:HasSelectionSet("5"), true)
        SelectUnits(nil)
        SEL.ApplySelectionSet("5")
        check("and the group selects it", names(), "ueb3201 uel0001")
        SelectUnits(nil)
        UISelectionByCategory("ueb3201", false, false, false, false)
        check("the other radar is upgraded too", selected(), 2)
        SelectUnits(nil)
        SEL.ApplySelectionSet("6")
        check("its group, unselected at the upgrade, selects nothing (as the original's)", selected(), 0)
        SelectUnits(nil)
    end
    LOG("TEST done: " .. failed .. " failed")
end)
