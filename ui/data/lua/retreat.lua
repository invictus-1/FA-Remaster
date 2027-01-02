-- FA Remastered: Retreat to Repair (an option, off unless chosen; Chris, 2027-01-01; asked for by players, GitHub issue
-- 15: hurt units go back by themselves, to a repair spot the player sets near the front). Once a second of the match the
-- player's units below the chosen share of their health are told to go back. They are told so with the player's own
-- ordinary orders (ui/user/user_units.cpp, "Retreat to Repair"): the simulation has no part in it, and a recording of the
-- match holds them as it holds a click.
--  * Aircraft go to an air staging platform with room, which mends them. Where there is none they go as the others do.
--  * The others go to the repair spot: one on land, one in the water for ships, each set and taken away with a key
--    (SpotHere). Without one, before the nearest engineering station, else the nearest factory. What mends them there is
--    the player's: a station, engineers on patrol.
--  * A unit told something else by the player on its way obeys, and is left alone until it has been mended above the
--    share again. Commanders and engineers stay out of it unless the player lets them in.
--  * Nothing in a replay, for a watcher, for an army that is out, and while the match is paused.
local Prefs = import('/lua/user/prefs.lua')
local UIUtil = import('/lua/ui/uiutil.lua')
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap

local kAbove = 0.05   -- (so much above the share a unit counts as mended: it may go back once more when it is hit again)
local kNear = 20      -- (a unit without an order within this of its place is there already)
local kArrived = 40   -- (a unit whose order is done is there this near its place: many together stand wide)
local kBefore = 10    -- (so far from a building's middle, on the units' side)
local kGrace = 30     -- (beats until an order given must show in the unit's queue)
local kTake = 15      -- (the key this near a spot takes it away)

-- The repair spots: land and sea, each {x, y, z} or false; what is known of each unit told to go back, by its id:
-- {what = 'going', 'there' or 'left' (the player told it something else), at = the beat of the order, x, z = where to,
-- dock = true for a platform}. It is kept until the unit is mended above the share or gone, also while it is carried. For
-- the tests too: orders, how many units were told so far.
State = { land = false, sea = false, units = {}, orders = 0 }

local my = { thread = false, tick = false, marks = {}, views = {} }

-- The player's choice: the share (0 for off), and whether engineers and commanders go too.
function Choice()
    local options = Prefs.GetFromCurrentProfile('options') or {}
    local share = options.remaster_retreat
    local who = options.remaster_retreat_who
    if type(share) ~= 'number' then share = 0 end
    if type(who) ~= 'number' then who = 0 end
    return share / 100, who == 1 or who == 3, who == 2 or who == 3
end

local function Apart(x, z, place)
    return math.sqrt((x - place.x) * (x - place.x) + (z - place.z) * (z - place.z))
end

-- Where a unit goes: the nearest spot for its kind, else the nearest station or factory; false for nowhere.
local function Place(row, homes)
    local best, far = false, 0
    local function Ask(place)
        local d = Apart(row.x, row.z, place)
        if not best or d < far then best, far = place, d end
    end
    if State.land and row.way ~= 'water' then Ask(State.land) end
    if State.sea and row.way ~= 'land' then Ask(State.sea) end
    if best then return best end
    for _, stations in { true, false } do
        for _, home in homes() do
            local fits = row.way == 'air' or row.way == 'both' or home.water == (row.way == 'water')
            if fits and home.station == stations then Ask(home) end
        end
        if best then return best end
    end
    return false
end

-- One look at the units, and the orders it leads to.
function Step()
    local share, engineers, commanders = Choice()
    if share <= 0 then State.units = {} return end
    local tick = GameTick()
    if tick == my.tick then return end  -- (paused)
    my.tick = tick
    local rows = moho64ui_RetreatHurt(math.min(1, share + kAbove))
    if not rows then State.units = {} return end
    local list = false
    local function Homes()
        if not list then list = moho64ui_RetreatHomes() end
        return list
    end
    local known, planes, groups = {}, {}, {}
    for _, row in rows do
        if (commanders or not row.commander) and (engineers or not row.engineer) then
            local unit = State.units[row.id]
            if unit and unit.dock and unit.what == 'going' and row.lost and not row.busy and not row.away then
                unit = nil  -- (its platform is gone: told anew)
            end
            if unit then
                known[row.id] = unit
                if row.away then
                    if unit.dock then unit.docked = true else unit.what = 'left' end  -- (carried, or on an upgrade: the player's doing)
                elseif unit.what ~= 'left' and not row.ours and tick - unit.at > kGrace then
                    -- (its order is gone: another stands there, or it was stopped on the way: the player's doing. Else it
                    -- has arrived, or has been on its platform.)
                    local came = unit.what == 'there' or unit.docked or unit.x and Apart(row.x, row.z, unit) < kArrived
                    unit.what = not row.busy and came and 'there' or 'left'
                end
                if unit.what == 'there' and row.way == 'air' and not row.busy and not row.away then table.insert(planes, row) end
            elseif row.share < share and not row.away then
                if row.way == 'air' then table.insert(planes, row) else table.insert(groups, row) end
            end
        end
    end
    State.units = known
    local function Told(row, what, x, z)
        State.units[row.id] = { what = what, at = tick, x = x, z = z, dock = not x }
    end
    -- the aircraft with a platform to go to; the rest of them as the others
    if planes[1] then
        local asked, docking = {}, {}
        for _, row in planes do table.insert(asked, row.unit) end
        for _, unit in moho64ui_RetreatDock(asked) do docking[unit:GetEntityId()] = true end
        for _, row in planes do
            if docking[row.unit:GetEntityId()] then
                Told(row, 'going')
                State.orders = State.orders + 1
            elseif not State.units[row.id] then
                table.insert(groups, row)
            end
        end
    end
    -- one order for all that go to the same place
    local byPlace = {}
    for _, row in groups do
        local place = Place(row, Homes)
        if place then
            if not row.busy and Apart(row.x, row.z, place) < kNear then
                Told(row, 'there', place.x, place.z)
            else
                byPlace[place] = byPlace[place] or {}
                table.insert(byPlace[place], row)
            end
        end
    end
    for place, going in byPlace do
        local units, x, z = {}, 0, 0
        for _, row in going do
            table.insert(units, row.unit)
            x, z = x + row.x, z + row.z
        end
        local count = table.getn(units)
        local toX, toZ = place.x, place.z
        if place.station ~= nil then  -- (a building: before it)
            x, z = x / count - place.x, z / count - place.z
            local far = math.sqrt(x * x + z * z)
            if far < 1 then x, z, far = 0, 1, 1 end  -- (they come from all sides)
            toX, toZ = toX + x / far * kBefore, toZ + z / far * kBefore
        end
        if moho64ui_RetreatTo(units, toX, toZ) then
            for _, row in going do Told(row, 'going', toX, toZ) end
            State.orders = State.orders + count
        end
    end
end

-- The mark of a spot on each view of the world: a green square with a white cross, and its name.
local function DropMarks()
    for _, mark in my.marks do
        if not IsDestroyed(mark) then mark:Destroy() end
    end
    my.marks, my.views = {}, {}
end
local function Mark(view, spot, text)
    local mark = Bitmap(view)
    mark:SetSolidColor('d0208038')
    mark:DisableHitTest()
    LayoutHelpers.SetDimensions(mark, 18, 18)
    for _, size in { { 12, 4 }, { 4, 12 } } do
        local bar = Bitmap(mark)
        bar:SetSolidColor('ffffffff')
        bar:DisableHitTest()
        LayoutHelpers.SetDimensions(bar, size[1], size[2])
        LayoutHelpers.AtCenterIn(bar, mark)
        LayoutHelpers.DepthOverParent(bar, mark, 1)
    end
    local name = UIUtil.CreateText(mark, LOC(text), 13, UIUtil.bodyFont)
    name:SetColor('ffb0f0c0')
    name:SetDropShadow(true)
    name:DisableHitTest()
    LayoutHelpers.CenteredBelow(name, mark, 2)
    local function Put()
        if IsDestroyed(view) then return end
        local at = view:Project(Vector(spot.x, spot.y, spot.z))
        mark.Left:Set(view.Left() + at.x - mark.Width() / 2)
        mark.Top:Set(view.Top() + at.y - mark.Height() / 2)
        local inside = at.x > 0 and at.y > 0 and at.x < view.Width() and at.y < view.Height()
        if inside and not view:IsHidden() then mark:Show() else mark:SetHidden(true) end
    end
    Put()
    mark:SetNeedsFrameUpdate(true)
    mark.OnFrame = function(self, delta) Put() end
    table.insert(my.marks, mark)
end
function ShowMarks()
    DropMarks()
    if Choice() <= 0 then return end
    for name, each in import('/lua/ui/game/worldview.lua').GetWorldViews() or {} do
        local view = each
        if view and name ~= 'MiniMap' and not IsDestroyed(view) then
            my.views[view] = true
            if State.land then Mark(view, State.land, "Repair spot") end
            if State.sea then Mark(view, State.sea, "Repair spot for ships") end
        end
    end
end

-- A view of the world that came since (the split screen on or off makes them anew): the marks on it too.
local function NewView()
    if not State.land and not State.sea or Choice() <= 0 then return false end
    for name, each in import('/lua/ui/game/worldview.lua').GetWorldViews() or {} do
        if each and name ~= 'MiniMap' and not IsDestroyed(each) and not my.views[each] then return true end
    end
    return false
end

-- The units told to go to a spot go to the new one (not those on their way to a platform).
local function Changed()
    for id, unit in State.units do
        if unit.what ~= 'left' and not unit.dock then State.units[id] = nil end
    end
    ShowMarks()
end

-- What the player reads for a moment, in the middle of the screen; for the tests: Said, the last one.
Said = ""
local function Say(text)
    Said = text
    import('/lua/ui/game/textdisplay.lua').PrintToScreen({ text = LOC(text), size = 20, color = 'ffb0f0c0', duration = 4, location = 'center' })
end

-- The key: the repair spot put where the mouse points, on land or in the water for ships; on a spot, that one taken away.
function SpotHere()
    if SessionIsReplay() or not rawget(_G, 'moho64ui_RetreatInWater') or GetFocusArmy() < 1 then return end
    local at = GetMouseWorldPos()
    if type(at) ~= 'table' or not at[1] or not at[3] then return end
    SpotAt(at[1], at[2], at[3])
end
function SpotAt(x, y, z)
    local water = moho64ui_RetreatInWater(x, z)
    local kind = water and 'sea' or 'land'
    local here = false
    for _, each in { 'land', 'sea' } do
        if State[each] and Apart(x, z, State[each]) < kTake and (not here or each == kind) then here = each end
    end
    if here then
        State[here] = false
        Say("Repair spot taken away")
    else
        State[kind] = { x = x, y = y, z = z }
        if Choice() <= 0 then
            Say("Repair spot set, but Retreat to Repair is off: turn it on in the Options")
        elseif water then
            Say("Repair spot set: damaged ships go there")
        else
            Say("Repair spot set: damaged units go there")
        end
    end
    Changed()
end

-- A saved game keeps the spots, and which units were told so far (/moho64ui/lua/savedgame.lua): what is under way then
-- keeps the order it has, and is left alone like one the player told something else.
function ToSave()
    local units, any = {}, false
    for id, unit in State.units do
        units[id], any = unit.what == 'there' and 'there' or 'left', true
    end
    if State.land or State.sea or any then return { land = State.land, sea = State.sea, units = units } end
end
function FromSave(saved)
    for _, kind in { 'land', 'sea' } do
        local spot = saved[kind]
        if type(spot) == 'table' and type(spot.x) == 'number' and type(spot.y) == 'number' and type(spot.z) == 'number' then State[kind] = spot end
    end
    for id, what in type(saved.units) == 'table' and saved.units or {} do
        if type(id) == 'string' and (what == 'there' or what == 'left') then State.units[id] = { what = what, at = GameTick() } end
    end
    ShowMarks()
end

-- The match's screen is there (hook/lua/ui/game/gamemain.lua). A program of before has none of the functions.
function Create()
    if my.thread then KillThread(my.thread) end
    my.thread = false
    if SessionIsReplay() or not rawget(_G, 'moho64ui_RetreatHurt') then return end
    my.thread = ForkThread(function()
        local shown = Choice() > 0
        while true do
            WaitSeconds(1)
            local good, why = pcall(Step)
            if not good then
                WARN("FA Remastered: Retreat to Repair: " .. tostring(why))
                return  -- (said once; the match goes on without it)
            end
            local on = Choice() > 0
            if on ~= shown or NewView() then
                shown = on
                ShowMarks()
            end
        end
    end)
end
