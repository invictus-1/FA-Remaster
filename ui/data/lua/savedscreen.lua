-- FA Remastered: what the player saw on the screen is in a saved game too, and comes back after a load.
-- The engine's savedgame.lua keeps the cameras, the control groups, the map split, the camera spots and positions, the
-- reason a recall cannot be asked for and the music, and leaves the rest ("Lost and not needed: the current selection,
-- as in the original", docs/ui-saveload.md). This file adds to its `state` by its Collect:
-- the units selected, the command mode and the build mode, the construction panel's tabs and scroll, the panels as they
-- were (collapsed or shown) and the idle list that was open, the reclaim labels, the interface hidden, the game's speed,
-- and the chat window with its log; and puts them back by its Restore.
-- Not kept: the Esc menu and the dialogs opened from it (a game saved from the menu is to go on after the load); what
-- belongs to the pointer (the unit card under it, the ghost of a building being placed, a button's glow); the objectives' and
-- the transmissions' logs, kept where no other file reaches; and, with the interface hidden at the
-- save, which of the panels under it were collapsed (the game keeps no such state then either) and the minimap's
-- state, which cannot be read then: the preference stratview holds it, and a load makes the minimap by it.
--
-- The restore is one step, taken after the interface's opening animations (gamemain.lua's InitialAnimations, ending in
-- HideGameUI('off')): while the interface is hidden a new selection builds no orders and no construction panel
-- (OnSelectionChanged), and those animations show every panel and the whole interface. The chat window comes first (it may
-- take the keyboard focus, which ends the build mode), then the selection, and after it what a new selection rebuilds or
-- ends: the command mode, the build mode, the panel's tabs; then each panel as it was, the minimap, the idle list, the
-- interface hidden, the speed. The end of those animations is the first frame at which the interface is no longer hidden
-- (gamemain.lua's gameUIHidden): the game's HideGameUI('off') sets that first and shows every panel in the same call.
-- Where the interface is not hidden for its opening (a campaign's), all is put back at once. Every step is on its own: one
-- that fails says so in the log and the others go on.
--
-- The camera is the engine's own to put back (savedgame.lua); this file does not move it.

local Game = '/lua/ui/game/'

-- A copy of `value` as a save keeps it: numbers, strings, booleans and tables of them, with no table twice in a
-- line; nil where there is anything else (a function, a userdata).
local function Plain(value, path, depth)
    local t = type(value)
    if t == 'number' or t == 'string' or t == 'boolean' then return value end
    if t ~= 'table' or depth > 40 or path[value] then return nil end
    path[value] = true
    local out = {}
    for k, v in value do
        local key, item = Plain(k, path, depth + 1), Plain(v, path, depth + 1)
        if key == nil or item == nil then
            path[value] = nil
            return nil
        end
        out[key] = item
    end
    path[value] = nil
    return out
end

-- What `fn` gives (false included), or nil with a line in the log where it fails.
local function taken(what, fn)
    local ok, value = pcall(fn)
    if not ok then
        WARN("moho64ui: a save's screen, " .. what .. ": " .. tostring(value))
        return nil
    end
    return value
end

function Collect(state)
    if GetCommandLineArg('/noscreen', 1) then return end  -- ("/noscreen 1" after "--": a save without the screen, and so a load without its return)
    local screen = {}
    local function of(name) return import(Game .. name .. '.lua') end
    taken('the selection', function()
        local ids = {}
        for _, unit in GetSelectedUnits() or {} do table.insert(ids, unit:GetEntityId()) end  -- (strings: a number in a save has 32 bits, an id can have more)
        screen.selected = ids[1] and ids or nil
    end)
    taken('the command mode', function()
        local args = of('commandmode').GetCommandMode()
        if args[1] then
            local data = args[2] == false and false or Plain(args[2], {}, 0)  -- (a mode whose data is not a save's: not kept)
            if data then screen.command = { mode = args[1], data = data } end
        end
    end)
    taken('the build mode', function() screen.buildMode = of('buildmode').IsInBuildMode() or nil end)
    taken('the construction panel', function()
        local controls = of('construction').controls
        local panel
        for _, name in { 'construction', 'selection', 'enhancement' } do
            local tab = controls[name .. 'Tab']
            if tab and tab:IsChecked() then panel = { top = name } end
        end
        if panel then
            for _, tab in controls.tabs or {} do
                if tab:IsChecked() then panel.tab = tab.ID end
            end
            panel.scroll = controls.choices and controls.choices.top
            panel.second = controls.secondaryChoices and controls.secondaryChoices.top
            screen.construction = panel
        end
    end)
    taken("the interface hidden and the panels", function()
        screen.uiHidden = of('gamemain').gameUIHidden or nil
        local avatars = of('avatars')
        for _, id in { 'engineer', 'factory' } do  -- (kept under a hidden interface too)
            local check = avatars.GetCheck and avatars.GetCheck(id)
            if check and check:IsChecked() then screen.idle = id end
        end
        if screen.uiHidden then return end  -- (hidden: every panel is taken in then, so which were collapsed is not to be read)
        local tabs, mfd, econ, score, groups, objectives = of('tabs'), of('multifunction'), of('economy'), of('score'), of('controlgroups'), of('objectives2')
        local function shut(control) return control and (control:IsHidden() or false) end  -- (nil: no such panel in this game)
        local hidden = {}
        hidden.tabs = shut(tabs.controls and tabs.controls.parent)
        hidden.mfd = shut(mfd.controls and mfd.controls.bg)
        hidden.economy = shut(econ.GUI and econ.GUI.bg)
        hidden.score = shut(score.controls and score.controls.bg)
        hidden.avatars = shut(avatars.controls and avatars.controls.avatarGroup)
        hidden.groups = shut(groups.controls and groups.controls.container)
        hidden.objectives = shut(objectives.controls and objectives.controls.bg)
        screen.hidden = next(hidden) and hidden or nil
    end)
    -- (not under a hidden interface: its window is taken in then, and GetMinimapState gives false whatever the player
    -- chose; put back as false, it switched the minimap off after the load. The preference stratview holds its state)
    if not screen.uiHidden then screen.minimap = taken('the minimap', function() return of('minimap').GetMinimapState() end) end
    taken('the reclaim labels', function() screen.reclaim = import(Game .. 'worldview.lua').viewLeft.ShowingReclaim or nil end)
    screen.speed = taken("the game's speed", GetGameSpeed)
    taken('the chat', function()
        local model = import(Game .. 'chat/ChatModel.lua').GetSingleton()
        local chat = { open = model.WindowVisible() or nil, pinned = model.Pinned() or nil, to = model.Recipient(), log = Plain(model.History(), {}, 0) }
        if chat.open or chat.pinned or (chat.log and next(chat.log)) then screen.chat = chat end
    end)
    state.screen = next(screen) and screen or nil
end

-- What `fn` does, with a line in the log where it fails.
local function put(what, fn)
    local ok, why = pcall(fn)
    if not ok then WARN("moho64ui: a loaded game's screen, " .. what .. ": " .. tostring(why)) end
end

-- The screen put back once the interface is shown (the top of the file).
local function PutBack(saved)
    local function of(name) return import(Game .. name .. '.lua') end
    if saved.reclaim then put('the reclaim labels', function() of('reclaim').ShowReclaim(true) end) end
    local chat = saved.chat
    if chat then
        put('the chat', function()
            local controller = import(Game .. 'chat/ChatController.lua')
            for _, entry in chat.log or {} do controller.AppendEntry(entry) end
            if chat.to then controller.SetRecipient(chat.to) end
            if chat.pinned then controller.SetPinned(true) end
            if chat.open then controller.OpenWindow() end
        end)
    end
    if saved.selected then
        put('the selection', function()
            local units = {}
            for _, id in saved.selected do
                local unit = GetUnitById(id)
                if unit and not unit:IsDead() then table.insert(units, unit) end
            end
            if units[1] then SelectUnits(units) end
        end)
    end
    if saved.command then put('the command mode', function() of('commandmode').StartCommandMode(saved.command.mode, saved.command.data) end) end
    if saved.buildMode and not of('buildmode').IsInBuildMode() then put('the build mode', function() of('buildmode').ToggleBuildMode() end) end
    local panel = saved.construction
    if panel then
        put('the construction panel', function()
            local construction = of('construction')
            local controls, top = construction.controls, construction.controls[panel.top .. 'Tab']
            if top and not top:IsChecked() then top:SetCheck(true) end
            local tab = panel.tab and construction.GetTabByID(panel.tab)
            if tab and not tab:IsChecked() then tab:SetCheck(true) end
            if panel.scroll and controls.choices then controls.choices.top = panel.scroll controls.choices:CalcVisible() end
            if panel.second and controls.secondaryChoices then controls.secondaryChoices.top = panel.second controls.secondaryChoices:CalcVisible() end
        end)
    end
    local hidden = saved.hidden or {}
    -- (each of these toggles flips its panel: a shown one is hidden, a hidden one shown)
    local function asSaved(name, what, find)
        if hidden[name] == nil then return end
        put(what, function()
            local control, toggle = find()
            if control and control:IsHidden() ~= hidden[name] then toggle(false) end
        end)
    end
    asSaved('tabs', 'the menu bar', function() local m = of('tabs') return m.controls.parent, m.ToggleTabDisplay end)
    asSaved('mfd', 'the multi-function panel', function() local m = of('multifunction') return m.controls.bg, m.ToggleMFDPanel end)
    asSaved('economy', 'the economy panel', function() local m = of('economy') return m.GUI.bg, m.ToggleEconPanel end)
    asSaved('score', 'the score panel', function() local m = of('score') return m.controls.bg, m.ToggleScoreControl end)
    asSaved('groups', 'control groups', function() local m = of('controlgroups') return m.controls.container, m.ToggleControlGroups end)
    asSaved('objectives', 'the objectives panel', function() local m = of('objectives2') return m.controls.bg, m.ToggleObjectives end)
    if hidden.avatars ~= nil then
        put('the avatars', function()
            local m = of('avatars')
            if m.controls.avatarGroup:IsHidden() ~= hidden.avatars then m.ToggleAvatars(false) end
        end)
    end
    if saved.minimap ~= nil then
        put('the minimap', function()
            local m = of('minimap')
            if m.GetMinimapState() ~= saved.minimap then m.ToggleMinimap() end
        end)
    end
    if saved.idle then
        put('the idle list', function()
            local check = of('avatars').GetCheck(saved.idle)  -- (none yet when no unit is idle)
            if check and not check:IsChecked() then check:SetCheck(true) end
        end)
    end
    if saved.uiHidden then put('the interface hidden', function() of('gamemain').HideGameUI('on') end) end
    if saved.speed then put("the game's speed", function() if GetGameSpeed() ~= saved.speed then SetGameSpeed(saved.speed) end end) end
end

-- The screen read again 1.5 seconds after it is put back (Collect into a clean table) and compared with what the save
-- kept: every difference a line in the log. For a script: `Checked` (the reading is over) and `Differences` (its lines:
-- none where all is as it was saved).
Checked, Differences = false, {}

local function compare(was, now, path, out)
    if type(was) == 'table' and type(now) == 'table' then
        local keys = {}
        for key in was do keys[key] = true end
        for key in now do keys[key] = true end
        local names = {}
        for key in keys do table.insert(names, key) end
        table.sort(names, function(a, b) return tostring(a) < tostring(b) end)
        for _, key in names do compare(was[key], now[key], path .. '.' .. tostring(key), out) end
    elseif was ~= now then
        table.insert(out, path .. ': saved ' .. tostring(was) .. ', now ' .. tostring(now))
    end
end

local function Check(saved)
    ForkThread(function()
        WaitSeconds(1.5)
        local now = {}
        put('the screen read again', function() Collect(now) end)
        local out = {}
        compare(saved, now.screen or {}, 'screen', out)
        for _, line in out do WARN("moho64ui: a loaded game's screen, not as it was saved: " .. line) end
        Checked, Differences = true, out
    end)
end

-- saved: what Collect put into the save's `state.screen`; nothing for a save that has none.
function Restore(saved)
    if not saved then return end
    local gamemain = import(Game .. 'gamemain.lua')
    if not gamemain.gameUIHidden then  -- (an opening that does not hide the interface: all at once)
        put("a loaded game's screen", function() PutBack(saved) end)
        put('the screen read again', function() Check(saved) end)
        return
    end
    -- The opening runs: the interface is hidden for its animations under the loading picture. The screen is put back
    -- then: the first frame at which the interface is no longer hidden.
    ForkThread(function()
        -- (the game's HideGameUI('off') sets its flag first and shows every panel in that call)
        while gamemain.gameUIHidden do WaitFrames(1) end
        put("a loaded game's screen", function() PutBack(saved) end)
        put('the screen read again', function() Check(saved) end)
    end)
end
