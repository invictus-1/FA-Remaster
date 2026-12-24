-- The game's own create unit window (createunit.lua as the game has it, without FAF) and the console command it gives
-- for each unit, CreateUnit <id> <army from 0> <x> <y>, the place one of the screen (user_units.cpp
-- CreateUnitCommand); and the armies' colours from the game's own list, some of them names ("DarkGreen"), for a
-- computer player whose ArmyColor the stock lobby left at 1 (session_bindings.cpp ArmyColorsGiven).
--   moho64ui --files plain --stage setup --session <a game with cheats, the second army PlayerColor 2, ArmyColor 1>
--     --game-lua ui/tests/plain_createunit.lua --frames 6000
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
local function near(a, b, within)
    return a ~= nil and b ~= nil and math.abs(a[1] - b[1]) <= within and math.abs(a[3] - b[3]) <= within
end

ForkThread(function()
    WaitSeconds(6)
    -- the colours
    local armies = GetArmiesTable().armiesTable
    check("the player's colour, the list's first", armies[1].color, "ffe80a0a")
    check("the computer player's by its PlayerColor, a name in the list, given in digits", armies[2].color, "ff006400")
    check("iconColor by its ArmyColor", armies[2].iconColor, "ffe80a0a")
    local civilians = 0
    for i, a in armies do
        if a.civilian then civilians = civilians + 1 check("civilian army " .. i .. ": the list's CivilianArmyColor (BurlyWood)", a.color .. " " .. a.iconColor, "ffdeb887 ffdeb887") end
    end
    check("the map has a civilian army", civilians > 0, true)

    -- the console command itself
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local p = GetArmyAvatars()[1]:GetPosition()
    local spot = {p[1] + 20, p[2], p[3] + 20}
    GetCamera("WorldCamera"):SnapTo(spot, nil, 110)
    WaitSeconds(0.5)
    local at = view:Project(spot)
    local x, y = math.floor(at.x + view.Left()), math.floor(at.y + view.Top())
    local under = UnProject(view, {x, y})
    moho64ui_MouseMove(x + 300, y + 200)
    for i = 1, 3 do ConExecuteSave("CreateUnit uel0201 0 " .. x .. " " .. y) end
    WaitSeconds(1.5)
    local tanks = made("uel0201", "LAND")
    check("CreateUnit three times: three tanks", table.getn(tanks), 3)
    local all = true
    for _, t in tanks do all = all and near(t:GetPosition(), under, 4) end
    check("all where the screen's point is, not under the mouse", all, true)
    ConExecuteSave("CreateUnit UEL0105 0 " .. x .. " " .. y)
    ConExecuteSave("CreateUnit uel0106 99 " .. x .. " " .. y)
    ConExecuteSave("CreateUnit nosuchunit 0 " .. x .. " " .. y)
    ConExecuteSave("CreateUnit uel0101")
    WaitSeconds(1.5)
    check("an id in capitals too", table.getn(made("uel0105", "LAND")), 1)
    check("an army that is not there: nothing", table.getn(made("uel0106", "LAND")), 0)
    local scouts = made("uel0101", "LAND")
    local mouse = UnProject(view, {x + 300, y + 200})
    check("without army and place: the player's own, under the mouse", table.getn(scouts) == 1 and near(scouts[1]:GetPosition(), mouse, 4), true)

    -- the window: opened at a place of the map, two units marked in its list, Create pressed
    local CU = import("/lua/ui/dialogs/createunit.lua")
    local place = {p[1] - 15, p[2], p[3] + 15}
    at = view:Project(place)
    x, y = math.floor(at.x + view.Left()), math.floor(at.y + view.Top())
    under = UnProject(view, {x, y})
    local before = table.getn(made("uel0201", "LAND"))
    CU.CreateDialog(x, y)
    WaitSeconds(0.5)
    local rows, create, list = {}, nil, nil
    local function walk(c)
        if not c or IsDestroyed(c) then return end
        if c.unitID and c.Checked ~= nil and not c:IsHidden() then table.insert(rows, c) end
        if c.unitList then list = c.unitList end
        if c.label and c.label.GetText and c.label:GetText() == "Create" then create = c end
    end
    GetFrame(0):ApplyFunction(walk)
    check("the window lists units", table.getn(rows) > 5, true)
    check("and has its Create button", create ~= nil, true)
    if list and create then
        local row
        for top = 0, 2000, 5 do
            list:ScrollSetTop("Vert", top)
            for _, r in rows do if r.unitID == "uel0201" and not r:IsHidden() then row = r end end
            if row then break end
        end
        check("the tank is in the list", row ~= nil, true)
        if row then
            local cx, cy = (row.Left() + row.Right()) / 2, (row.Top() + row.Bottom()) / 2
            moho64ui_MouseMove(cx, cy)
            WaitSeconds(0.2)
            moho64ui_MouseButton("Left", true, cx, cy, "")
            moho64ui_MouseButton("Left", false, cx, cy, "")
            WaitSeconds(0.2)
            cx, cy = (create.Left() + create.Right()) / 2, (create.Top() + create.Bottom()) / 2
            moho64ui_MouseMove(cx, cy)
            WaitSeconds(0.2)
            moho64ui_MouseButton("Left", true, cx, cy, "")
            moho64ui_MouseButton("Left", false, cx, cy, "")
            WaitSeconds(1.5)
            tanks = made("uel0201", "LAND")
            check("a unit clicked and Create pressed: one tank more", table.getn(tanks), before + 1)
            local there = false
            for _, t in tanks do there = there or near(t:GetPosition(), under, 4) end
            check("where the window was opened", there, true)
        end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
