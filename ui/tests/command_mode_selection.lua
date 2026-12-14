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
-- - a unit of the selection dies while another stays: FAF's script brings the mode back (gamemain.lua).
-- Run it like orderlines.lua (a launched game with CheatsEnabled = "true", session_ai_cheats.lua), --frames 3000.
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
    SelectUnits(nil)
    LOG("TEST done: " .. failed .. " failed")
end)
