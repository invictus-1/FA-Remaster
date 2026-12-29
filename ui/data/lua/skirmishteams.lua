-- FA Remastered without FAF: teams in the skirmish setup (ours, not the game's; Chris, 2026-12-29, from the test on another PC: "make
-- it easier to set teams and see them on map"). The plain lobby had a small drop-down in each row and grey marks on its map; eight
-- players stood five against three and nothing said so. Here: every start place on the map in its player's colour, framed in the
-- team's, with the team's number; a click takes the place to the next team, a right click back; the usual set-ups by one button; how
-- many each team has, plain to see when they are uneven; and the map large, with the names.
-- Used by /lua/ui/lobby/lobby.lua's hook (ui/data/plain/hook), in a skirmish only: a LAN game keeps the game's own. FAF's lobby has its
-- own way and is not touched. `lobby` is what that hook gives: Settings() (the lobby's gameInfo), Gui(), Me() (the player's slot),
-- Colour(index), SetTeams({ [slot] = team }), SetRandom(on), MoveTo(slot), Close(slot), Fill(key, name) (that computer player in every
-- open place), Clear() (the computer players out).
-- A player's Team is the game's number: 1 none, 2 to 5 the teams named 1 to 4.
local UIUtil = import('/lua/ui/uiutil.lua')
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local Group = import('/lua/maui/group.lua').Group

local kTeams = { 'FF9AA6B2', 'FF45A0FF', 'FFFF7433', 'FF58CC62', 'FFF4CF45' }  -- (none, 1, 2, 3, 4)
local kEdge, kBack, kOver, kText, kDim, kWarn = 'FF5E93AD', 'E0081018', 'FF17405A', 'FFE4EEF4', 'FF9FB4C0', 'FFFFB640'

-- For the tests: panel (the strip under the players), window (the large map or false), marks (by slot, the small map's),
-- status (the counts as one line), uneven, places ({ [slot] = { x, y } } from 0 to 1), list (the computer players to choose from or false).
State = { panel = false, window = false, list = false, marks = {}, status = "", uneven = false, places = {} }

local function Size(control, width, height)
    control.Width:Set(LayoutHelpers.ScaleNumber(width))
    control.Height:Set(LayoutHelpers.ScaleNumber(height))
end

local function Solid(parent, colour)
    local b = Bitmap(parent)
    b:SetSolidColor(colour)
    b:DisableHitTest()
    return b
end

local function Inside(control, parent, by)
    by = LayoutHelpers.ScaleNumber(by)
    control.Left:Set(function() return parent.Left() + by end)
    control.Top:Set(function() return parent.Top() + by end)
    control.Right:Set(function() return parent.Right() - by end)
    control.Bottom:Set(function() return parent.Bottom() - by end)
end

local function Click()
    PlaySound(Sound({ Bank = 'Interface', Cue = 'UI_Tab_Click_01' }))
end

-- The players' slots, in order.
local function Taken(settings)
    local slots = {}
    for slot = 1, 16 do if settings.PlayerOptions[slot] then table.insert(slots, slot) end end
    return slots
end

-- Two teams of one size (or one more in one of them) by where the places lie: `way` 'x' left against right, 'y' top against bottom,
-- nil whichever way parts the two halves furthest, slanting ones too (Seton's Clutch lies from corner to corner). Slot -> team;
-- the first team is the left or upper one, without a way the one of slot `me`.
function Sides(places, slots, way, me)
    local ways = { { 'x', 1, 0 }, { 'y', 0, 1 }, { 'd', 0.7071, 0.7071 }, { 'u', 0.7071, -0.7071 } }
    local best
    for _, w in ways do
        if way == nil or way == w[1] then
            local line = {}
            for _, slot in slots do
                local p = places[slot]
                if p then table.insert(line, { slot = slot, at = p[1] * w[2] + p[2] * w[3] }) end
            end
            table.sort(line, function(a, b) if a.at == b.at then return a.slot < b.slot end return a.at < b.at end)
            local n = table.getn(line)
            if n < 2 then return nil end
            for _, half in { math.floor(n / 2), math.ceil(n / 2) } do
                local gap = line[half + 1].at - line[half].at
                if not best or gap > best.gap + 0.0001 then best = { gap = gap, line = line, half = half } end
            end
        end
    end
    local teams = {}
    for i, one in best.line do teams[one.slot] = i <= best.half and 2 or 3 end
    if way == nil and me and teams[me] == 3 then
        for slot, team in teams do teams[slot] = 5 - team end
    end
    return teams
end

-- The team after (or before: `back`) a slot's: the teams in use, at least two, then none.
function Next(settings, slot, back)
    local last = 3
    for _, player in settings.PlayerOptions do if player then last = math.max(last, player.Team or 1) end end
    local team = settings.PlayerOptions[slot].Team or 1
    if back then return team == 1 and last or team - 1 end
    return team >= last and 1 or team + 1
end

-- How many each team has: a table of { team, count } for those with any, the whole count, and whether the teams are uneven (two
-- teams or more of different sizes, or some with a team and some without).
function Counts(settings)
    local count, all = { 0, 0, 0, 0, 0 }, 0
    for _, slot in Taken(settings) do
        local team = settings.PlayerOptions[slot].Team or 1
        count[team] = count[team] + 1
        all = all + 1
    end
    local list, size, uneven = {}, nil, false
    for _, team in { 2, 3, 4, 5, 1 } do
        if count[team] > 0 then
            table.insert(list, { team, count[team] })
            if team > 1 then
                if size and size ~= count[team] then uneven = true end
                size = size or count[team]
            elseif size then
                uneven = true
            end
        end
    end
    return list, all, uneven
end

-- One start place: the player's colour in a frame of the team's, the team's number on it; the player's own has a white edge. An
-- empty place is dark, a closed one has a cross. `name`: a control for the name below it too.
local function Mark(parent, lobby, slot, size, name)
    local settings = lobby.Settings()
    local player, random = settings.PlayerOptions[slot], settings.GameOptions.TeamSpawn == 'random'
    if random then player = nil end
    local mark = Bitmap(parent)
    Size(mark, size, size)
    local mine = player and slot == lobby.Me()
    mark:SetSolidColor(mine and 'FFFFFFFF' or 'FF000000')
    local frame, inner = Solid(mark, player and kTeams[player.Team or 1] or 'FF55606A'), nil
    Inside(frame, mark, mine and size > 24 and 2 or 1)
    inner = Solid(mark, player and lobby.Colour(player.PlayerColor) or 'FF20282E')
    Inside(inner, mark, size > 24 and 6 or 4)
    local function Over(control, by) control.Depth:Set(function() return mark.Depth() + by end) end
    Over(frame, 1)
    Over(inner, 2)
    local text = random and "?" or settings.ClosedSlots[slot] and "X" or player and (player.Team or 1) > 1 and tostring(player.Team - 1) or ""
    if text ~= "" then
        mark.number = UIUtil.CreateText(mark, text, size > 24 and 18 or 12, UIUtil.titleFont)
        mark.number:SetDropShadow(true)
        mark.number:SetColor(text == "X" and 'FFFF5040' or 'FFFFFFFF')
        mark.number:DisableHitTest()
        LayoutHelpers.AtCenterIn(mark.number, mark)
        Over(mark.number, 3)
    end
    if name and not random and (player or settings.ClosedSlots[slot] == nil) then
        local shade = Solid(mark, '99000000')
        mark.name = UIUtil.CreateText(mark, player and LOC(player.PlayerName) or LOC("<LOC lobui_0219>Open"), 13, UIUtil.bodyFont)
        mark.name:SetColor(mine and 'FFFFFFFF' or kText)
        mark.name:DisableHitTest()
        LayoutHelpers.CenteredBelow(mark.name, mark, 2)
        shade.Left:Set(function() return mark.name.Left() - 4 end)
        shade.Right:Set(function() return mark.name.Right() + 4 end)
        shade.Top:Set(mark.name.Top)
        shade.Bottom:Set(mark.name.Bottom)
        Over(shade, 4)
        Over(mark.name, 5)
    end
    mark.HandleEvent = function(self, event)
        local gui = lobby.Gui()
        if event.Type == 'MouseEnter' or event.Type == 'MouseExit' then
            if not random and gui.slots[slot] and not settings.ClosedSlots[slot] then gui.slots[slot].name:HandleEvent(event) end  -- (its row shows it, as the game's own marks do)
            return true
        elseif event.Type == 'ButtonPress' or event.Type == 'ButtonDClick' then
            local left, right = event.Modifiers.Left, event.Modifiers.Right
            if not left and not right then return false end
            Click()
            -- (each of these draws the marks anew: nothing of this one is used after it)
            if random then lobby.SetRandom(false)
            elseif player then lobby.SetTeams({ [slot] = Next(settings, slot, right) })
            elseif left then lobby.MoveTo(slot)
            else lobby.Close(slot) end
            return true
        end
        return false
    end
    return mark
end

-- A flat button of ours: `does` on a click, `hint` told to `say` while the mouse is on it.
local function Flat(parent, label, width, does, say, hint)
    local button = Bitmap(parent)
    button:SetSolidColor(kEdge)
    Size(button, width, 26)
    local inner = Solid(button, kBack)
    Inside(inner, button, 1)
    inner.Depth:Set(function() return button.Depth() + 1 end)
    button.label = UIUtil.CreateText(button, label, 13, UIUtil.bodyFont)
    button.label:SetColor(kText)
    button.label:DisableHitTest()
    button.label.Depth:Set(function() return button.Depth() + 2 end)
    LayoutHelpers.AtCenterIn(button.label, button)
    button.OnClick = does
    button.HandleEvent = function(self, event)
        if event.Type == 'MouseEnter' then
            inner:SetSolidColor(kOver)
            say(hint)
        elseif event.Type == 'MouseExit' then
            inner:SetSolidColor(kBack)
            say(nil)
        elseif event.Type == 'ButtonPress' or event.Type == 'ButtonDClick' then
            if not event.Modifiers.Left then return false end
            Click()
            self:OnClick()
        else
            return false
        end
        return true
    end
    return button
end

-- A text smaller where it is long.
local function Fit(text, most, size)
    for size = size, 9, -1 do
        text:SetFont(UIUtil.bodyFont, size)
        if text.Width() <= LayoutHelpers.ScaleNumber(most) then return end
    end
end

-- The computer player that Fill Slots puts in: the one chosen last (kept in the profile), Adaptive at first. The game's own list has
-- them all, a mod's too.
local function Chosen()
    local kept, first = import('/lua/user/prefs.lua').GetFromCurrentProfile('Remaster_Fill_AI'), nil
    for _, ai in import('/lua/ui/lobby/aitypes.lua').aitypes do
        if ai.key == kept then return ai end
        if not first or ai.key == 'adaptive' then first = ai end
    end
    return first
end

function CloseList()
    local list = State.list
    import('/lua/ui/uimain.lua').RemasterEscapeDrop(CloseList)
    if not list then return end
    State.list = false
    if not IsDestroyed(list) then list:Destroy() end
    local gui = list.lobby.Gui()
    if not State.window and gui and gui.chatEdit and not IsDestroyed(gui.chatEdit) then gui.chatEdit:AcquireFocus() end
end

-- The computer players to choose from, above `button` (there is no room below it). A click beside the list or Escape closes it.
local function OpenList(button, lobby)
    if State.list then return end
    local gui = lobby.Gui()
    local cover = Bitmap(gui)
    cover:SetSolidColor('00000000')
    LayoutHelpers.FillParent(cover, GetFrame(0))
    cover.Depth:Set(GetFrame(0):GetTopmostDepth() + 1)
    cover.lobby, cover.rows = lobby, {}
    State.list = cover
    cover.HandleEvent = function(self, event)
        if event.Type == 'ButtonPress' then CloseList() end
        return true
    end
    local kRows, kWide, kHigh = 14, 150, 23
    local chosen, all = Chosen(), import('/lua/ui/lobby/aitypes.lua').aitypes
    local rows = math.min(kRows, table.getn(all))
    for i, ai in all do
        local ai, column, row = ai, math.floor((i - 1) / kRows), math.mod(i - 1, kRows)
        local entry = Flat(cover, ai.name, kWide, function()
            import('/lua/user/prefs.lua').SetToCurrentProfile('Remaster_Fill_AI', ai.key)
            CloseList()
            State.panel.Refresh()
            if State.window then State.window.Refresh() end
        end, function() end)
        entry.Height:Set(LayoutHelpers.ScaleNumber(kHigh + 1))  -- (one line between two of them)
        entry.Left:Set(function() return button.Left() + LayoutHelpers.ScaleNumber(column * (kWide - 1)) end)
        entry.Top:Set(function() return button.Top() - LayoutHelpers.ScaleNumber((rows - row) * kHigh + 3) end)
        Fit(entry.label, kWide - 10, 13)
        if ai == chosen then entry.label:SetColor(kTeams[5]) end
        cover.rows[ai.key] = entry
    end
    if gui.chatEdit then gui.chatEdit:AbandonFocus() end
    import('/lua/ui/uimain.lua').RemasterEscapePush(CloseList)
end

-- The strip: the counts, the usual set-ups, how the places are given out, the computer players all at once. 690 wide, 100 high. `large`: the large map's own.
local function Strip(parent, lobby, large)
    local strip = Group(parent)
    Size(strip, 690, 100)
    local title = UIUtil.CreateText(strip, "Teams", 16, UIUtil.titleFont)
    title:SetColor(UIUtil.fontColor)
    LayoutHelpers.AtLeftTopIn(title, strip, 2, 2)
    strip.chips = {}
    strip.hint = UIUtil.CreateText(strip, "", 12, UIUtil.bodyFont)
    strip.hint:SetColor(kDim)
    LayoutHelpers.AtLeftTopIn(strip.hint, strip, 2, 82)
    local function Say(text)
        strip.hint:SetText(LOC(text or lobby.Settings().GameOptions.TeamSpawn == 'random' and
            "The start places are drawn when the match starts. Click a place on the map to fix them." or
            "Click a place on the map for the next team, right click for the one before. You move to an open place."))
    end
    local function Set(way)
        return function()
            local settings = lobby.Settings()
            local slots, teams = Taken(settings), {}
            if way == 'odd' then
                for _, slot in slots do teams[slot] = math.mod(slot, 2) == 1 and 2 or 3 end
            elseif way == 'alone' then
                for _, slot in slots do teams[slot] = 1 end
            else
                if settings.GameOptions.TeamSpawn == 'random' then lobby.SetRandom(false) end  -- (sides mean something only on fixed places)
                teams = Sides(State.places, slots, way ~= 'sides' and way or nil, lobby.Me())
            end
            if teams then lobby.SetTeams(teams) end
        end
    end
    strip.buttons = {}
    for i, one in {
        { "Two Sides", 'sides', "Two teams of one size, by how the start places lie on this map." },
        { "Left / Right", 'x', "The left half of the start places against the right half." },
        { "Top / Bottom", 'y', "The upper half of the start places against the lower half." },
        { "Odd / Even", 'odd', "Rows 1, 3, 5, 7 against rows 2, 4, 6, 8." },
        { "Everyone Alone", 'alone', "No teams: everyone against everyone." },
    } do
        local button = Flat(strip, one[1], 133, Set(one[2]), Say, one[3])
        LayoutHelpers.AtLeftTopIn(button, strip, (i - 1) * 139, 24)
        strip.buttons[one[2]] = button
    end
    strip.places = Flat(strip, "", 186, function() lobby.SetRandom(lobby.Settings().GameOptions.TeamSpawn ~= 'random') end, Say,
        "Fixed: everyone starts where the map shows. Random: the places are drawn when the match starts.")
    LayoutHelpers.AtLeftTopIn(strip.places, strip, 0, 54)
    strip.ai = Flat(strip, "", 150, function() OpenList(strip.ai, lobby) end, Say, "The computer player that Fill Slots puts in.")
    LayoutHelpers.AtLeftTopIn(strip.ai, strip, 192, 54)
    for k = 0, 4 do  -- (a small arrow: there is a list)
        local i, line = k, Solid(strip.ai, kDim)
        Size(line, 1 + 2 * i, 1)
        line.Left:Set(function() return strip.ai.Right() - LayoutHelpers.ScaleNumber(11 + i) end)
        line.Top:Set(function() return strip.ai.Top() + LayoutHelpers.ScaleNumber(11 + i) end)
        line.Depth:Set(function() return strip.ai.Depth() + 2 end)
    end
    strip.fill = Flat(strip, "Fill Slots", 102, function()
        local ai = Chosen()
        if ai then lobby.Fill(ai.key, ai.name) end
    end, Say, "This computer player into every open place. Whoever is there already stays, and so do closed places.")
    LayoutHelpers.AtLeftTopIn(strip.fill, strip, 348, 54)
    strip.clear = Flat(strip, "Clear Slots", 102, function() lobby.Clear() end, Say, "All computer players out. You stay, and closed places stay closed.")
    LayoutHelpers.AtLeftTopIn(strip.clear, strip, 456, 54)
    strip.large = Flat(strip, large and "<LOC _Close>Close" or "Large Map", 126, function() if large then CloseLarge() else OpenLarge(lobby) end end, Say,
        large and "Back to the skirmish setup." or "The map large, with everyone's name.")
    LayoutHelpers.AtLeftTopIn(strip.large, strip, 564, 54)

    function strip.Refresh()
        for _, chip in strip.chips do chip:Destroy() end
        strip.chips = {}
        local list, all, uneven = Counts(lobby.Settings())
        local line, left = {}, 80
        local function Chip(text, colour, square)
            local chip = Group(strip)
            chip:DisableHitTest()
            local t = UIUtil.CreateText(chip, text, 15, UIUtil.bodyFont)
            t:SetColor(colour)
            t:DisableHitTest()
            if square then
                local s = Solid(chip, square)
                Size(s, 10, 10)
                LayoutHelpers.AtLeftIn(s, chip)
                LayoutHelpers.AtVerticalCenterIn(s, chip)
            end
            LayoutHelpers.AtLeftIn(t, chip, square and 15 or 0)
            LayoutHelpers.AtVerticalCenterIn(t, chip)
            chip.Width:Set(function() return t.Right() - chip.Left() end)
            chip.Height:Set(LayoutHelpers.ScaleNumber(20))
            chip.Top:Set(function() return strip.Top() + LayoutHelpers.ScaleNumber(1) end)
            local before = strip.chips[table.getn(strip.chips)]
            if before then chip.Left:Set(function() return before.Right() + LayoutHelpers.ScaleNumber(18) end)
            else chip.Left:Set(function() return title.Right() + LayoutHelpers.ScaleNumber(20) end) end
            table.insert(strip.chips, chip)
            table.insert(line, text)
        end
        local teams = table.getn(list)
        if teams == 1 and list[1][1] == 1 then
            Chip(string.format(LOC("Everyone alone: %d"), all), kText, kTeams[1])
        else
            for _, one in list do
                Chip(one[1] == 1 and string.format(LOC("Alone: %d"), one[2]) or string.format(LOC("Team %d: %d"), one[1] - 1, one[2]), kText, kTeams[one[1]])
            end
            if teams == 1 and all > 1 and lobby.Settings().GameOptions.Victory ~= 'sandbox' then Chip(LOC("A match needs at least two teams"), kWarn)
            elseif uneven then Chip(LOC("Uneven"), kWarn) end
        end
        State.status, State.uneven = table.concat(line, "  "), uneven
        local ai = Chosen()
        strip.ai.label:SetText(LOC(ai and ai.name or ""))
        Fit(strip.ai.label, 116, 13)
        strip.places.label:SetText(LOC(lobby.Settings().GameOptions.TeamSpawn == 'random' and "Start Places: Random" or "Start Places: Fixed"))
        Say(nil)
    end
    return strip
end

-- The marks over a map drawn by `view`.
local function Marks(view, lobby, size, names)
    local marks = {}
    for slot, p in State.places do
        local mark, x, y = Mark(view, lobby, slot, size, names), p[1], p[2]
        -- (whole inside the map, also at its edge)
        mark.Left:Set(function() return math.floor(math.max(view.Left(), math.min(view.Right() - mark.Width(), view.Left() + x * view.Width() - mark.Width() / 2))) end)
        mark.Top:Set(function() return math.floor(math.max(view.Top(), math.min(view.Bottom() - mark.Height(), view.Top() + y * view.Height() - mark.Height() / 2))) end)
        mark.Depth:Set(function() return view.Depth() + 20 end)
        marks[slot] = mark
    end
    return marks
end

function CloseLarge()
    local window = State.window
    import('/lua/ui/uimain.lua').RemasterEscapeDrop(CloseLarge)
    if not window then return end
    State.window = false
    if not IsDestroyed(window) then window:Destroy() end
    local gui = window.lobby.Gui()
    if gui and gui.chatEdit and not IsDestroyed(gui.chatEdit) then gui.chatEdit:AcquireFocus() end
end

-- The map large over the setup, the same strip below it. A click beside it or Escape closes it.
function OpenLarge(lobby)
    if State.window then return end
    local gui = lobby.Gui()
    local cover = Bitmap(gui)
    cover:SetSolidColor('B0000000')
    LayoutHelpers.FillParent(cover, GetFrame(0))
    cover.Depth:Set(GetFrame(0):GetTopmostDepth() + 1)  -- (once: a rule of the topmost depth would ask itself)
    cover.lobby = lobby
    cover.Refresh = function() end
    State.window = cover  -- (from here on a click closes it, whatever goes wrong below)
    cover.HandleEvent = function(self, event)
        if event.Type == 'ButtonPress' then CloseLarge() end
        return true
    end
    local window = Bitmap(cover)
    window:SetSolidColor(kEdge)
    window.HandleEvent = function(self, event) return true end
    local back = Solid(window, 'FF0B141B')
    Inside(back, window, 1)
    local side = math.min(620, math.floor(LayoutHelpers.InvScaleNumber(GetFrame(0).Height())) - 190)
    Size(window, math.max(side, 690) + 40, side + 164)
    LayoutHelpers.AtCenterIn(window, GetFrame(0))
    cover.title = UIUtil.CreateText(window, gui.mapName:GetText(), 18, UIUtil.titleFont)
    LayoutHelpers.AtTopIn(cover.title, window, 10)
    LayoutHelpers.AtHorizontalCenterIn(cover.title, window)
    cover.view = import('/lua/ui/controls/mappreview.lua').MapPreview(window)
    Size(cover.view, side, side)
    LayoutHelpers.AtTopIn(cover.view, window, 40)
    LayoutHelpers.AtHorizontalCenterIn(cover.view, window)
    if State.scenario and not cover.view:SetTexture(State.scenario.preview) then cover.view:SetTextureFromMap(State.scenario.map) end
    cover.strip = Strip(window, lobby, true)
    LayoutHelpers.AtBottomIn(cover.strip, window, 8)
    LayoutHelpers.AtHorizontalCenterIn(cover.strip, window)
    cover.marks = {}
    function cover.Refresh()
        for _, mark in cover.marks do mark:Destroy() end
        cover.marks = Marks(cover.view, lobby, 32, true)
        cover.strip.Refresh()
    end
    cover.Refresh()
    if gui.chatEdit then gui.chatEdit:AbandonFocus() end
    import('/lua/ui/uimain.lua').RemasterEscapePush(CloseLarge)
end

-- The map's name in its box, smaller where it is long.
local function FitName(text, most)
    for size = 16, 9, -1 do
        text:SetFont(UIUtil.titleFont, size)
        if text.Width() <= LayoutHelpers.ScaleNumber(most) then return end
    end
end

-- After the lobby has drawn itself anew (`scenario`: its map, nil without one).
function Refresh(lobby, scenario)
    local gui = lobby.Gui()
    if not State.panel or IsDestroyed(State.panel) then return end
    State.scenario, State.places, State.marks = scenario, {}, {}
    if scenario and scenario.size and gui.posGroup then
        local MapUtil = import('/lua/ui/maputil.lua')
        local starts, armies = MapUtil.GetStartPositions(scenario), MapUtil.GetArmies(scenario) or {}
        for slot, army in armies do
            local at = starts and starts[army]
            -- (a map may have more places than this setup has rows: a player moved there would be gone from it)
            if at and gui.slots[slot] then State.places[slot] = { at[1] / scenario.size[1], at[2] / scenario.size[2] } end
        end
        State.marks = Marks(gui.posGroup, lobby, 18)
        for slot in armies do
            local game = gui.markers[slot]
            if game then  -- (the game's own mark gives way; its light for the row under the mouse stays)
                game.marker:SetSolidColor('00000000')
                game.marker:DisableHitTest()
                game.teamIndicator:Hide()
                game.markerOverlay:Hide()
                game.markerOverlay:DisableHitTest(true)
            end
        end
    end
    FitName(gui.mapName, 208)
    local settings = lobby.Settings()
    for slot, bar in State.panel.bars do
        local player = settings.PlayerOptions[slot]
        if player and not gui.slots[slot].closed then
            bar:Show()
            bar:SetSolidColor(kTeams[player.Team or 1])
        else
            bar:Hide()
        end
    end
    State.panel.Refresh()
    if State.window and not IsDestroyed(State.window) then State.window.Refresh() end
end

-- Once, as the lobby's window is made.
function Attach(lobby)
    local gui = lobby.Gui()
    State.window, State.list, State.lobby = false, false, lobby
    State.panel = Strip(gui.observerPanel, lobby)
    LayoutHelpers.AtLeftTopIn(State.panel, gui.observerPanel, 9, 9)
    State.panel.bars = {}
    for slot, row in gui.slots do
        local bar = Solid(row, kTeams[1])
        Size(bar, 4, 24)
        LayoutHelpers.AtLeftIn(bar, gui.panel, 42)
        LayoutHelpers.AtVerticalCenterIn(bar, row)
        State.panel.bars[slot] = bar
    end
    -- (a click on the small map beside the places: the large one)
    local small = gui.mapView
    small.HandleEvent = function(self, event)
        if event.Type == 'ButtonPress' and event.Modifiers.Left then
            Click()
            OpenLarge(lobby)
            return true
        end
        return false
    end
end
