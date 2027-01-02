-- FA Remastered: the interface's part of a saved game (docs/ui-saveload.md). Collect runs as a game is saved, Restore
-- once a loaded game's screen is made. The host keeps both tables in the save's file.

-- What the game's start told the interface (hook/lua/UserSync.lua), given to a loaded game's scripts before its screen;
-- and what only the interface knows: the camera, the control groups, an objective's countdown; and (2026-12-18) the
-- screen as the player left it: the selection, the panels, the chat (below, "The game's screen").
-- (from 2026-12-17 on: what a save made before does not have, each part by itself: one that fails, with a mod's script in
-- the place of the game's, costs neither the save's other parts nor a loaded game's)
local function Part(name, func)
    local worked, value = pcall(func)
    if not worked then WARN("FA Remastered: the saved game's " .. name .. ": " .. tostring(value)) end
    if worked then return value end
end

-- The game's screen as the player left it (the idea of GitHub PR 25, 2026-12-18; ours): what the interface alone knows
-- and can set again, read as the game is saved and put back when a loaded game's screen is first shown (gamemain.lua's
-- hook: the opening's HideGameUI('off'), or a campaign's first frame, whose screen is never hidden). Each item by
-- itself: one that cannot be read is not kept, one that fails to go back costs none of the others. Some 1.5 s after
-- the screen shows, every kept item is read again and one that differs is said in the log.
-- Not kept: the Esc menu and dialogs, the pointer, the objective and transmission logs (the game's own tell them again).
-- A hidden interface (HideGameUI) is saved as such; the panels' collapse arrows keep their state while it is hidden, so
-- they are read all the same. At the load they are put back while the screen shows (the game's own opening shows it,
-- its panels sliding in), and once they have settled the interface is hidden again.
local function Arrow(control) return control:IsChecked() and true or false end

-- The panels with a collapse arrow: the module, its table of controls, the part that slides, and its own toggle
local panels = {
    {name = 'menu', file = '/lua/ui/game/tabs.lua', group = 'parent', toggle = function(m) m.ToggleTabDisplay() end},
    {name = 'economy', file = '/lua/ui/game/economy.lua', controls = 'GUI', group = 'bg', toggle = function(m) m.ToggleEconPanel() end},
    {name = 'score', file = '/lua/ui/game/score.lua', group = 'bg', toggle = function(m, collapse) m.ToggleScoreControl(not collapse) end},
    {name = 'multifunction', file = '/lua/ui/game/multifunction.lua', group = 'bg', toggle = function(m) m.ToggleMFDPanel() end},
    {name = 'avatars', file = '/lua/ui/game/avatars.lua', group = 'avatarGroup', toggle = function(m) m.ToggleAvatars() end},
    -- (its panel is hidden while there is no group at all: not shown by the toggle then)
    {name = 'control groups', file = '/lua/ui/game/controlgroups.lua', group = 'container', toggle = function(m) m.ToggleControlGroups() end,
        ready = function(m) return not table.empty(m.controls.groups or {}) end},
    {name = 'objectives', file = '/lua/ui/game/objectives2.lua', group = 'bg', toggle = function(m, collapse) m.ToggleObjectives(not collapse) end},
}
local function Panel(p)
    local m = import(p.file)
    local c = m[p.controls or 'controls']
    if c and c.collapseArrow and c[p.group] and not IsDestroyed(c.collapseArrow) and not IsDestroyed(c[p.group]) then return m, c end
end
-- (the panels' slides over: the opening's, or a collapse; at most 1.5 s, by the clock: a slide's length is in time, and
-- a fast screen's 60 frames are a quarter second)
local function Settle()
    local from = GetSystemTimeSeconds()
    while GetSystemTimeSeconds() - from < 1.5 do
        local moving = Part("screen's panels", function()
            for _, p in panels do
                local m, c = Panel(p)
                if c and c[p.group]:NeedsFrameUpdate() then return true end
            end
        end)
        if not moving then return end
        WaitFrames(1)
    end
end

local function Gamemain() return import('/lua/ui/game/gamemain.lua') end
local function Chat() return import('/lua/ui/game/chat/ChatModel.lua').GetSingleton() end

-- Each item: its name in the log, `read` (a value the save's file can keep: no units, no functions), `put` (that value
-- back), the `stage` it goes back in (1: at once; 2: once the panels have heard of the selection; 3: once the opening's
-- panels have settled; 4: once those have settled again), and, where a plain comparison does not fit, `same` and `text`.
local screenItems = {
    {name = "game speed", stage = 1,
        read = function() return GetGameSpeed() end,
        put = function(speed) if GetGameSpeed() ~= speed then SetGameSpeed(speed) end end},
    {name = "reclaim labels", stage = 1,
        read = function()
            -- (held down, Ctrl shows them for as long as it is: the toggle's state is not known then)
            if IsKeyDown('Control') then return nil end
            return import('/lua/ui/game/worldview.lua').viewLeft.ShowingReclaim and true or false
        end,
        put = function(on)
            if on ~= (import('/lua/ui/game/worldview.lua').viewLeft.ShowingReclaim and true or false) then
                import('/lua/ui/game/reclaim.lua').ShowReclaim(on)
            end
        end},
    {name = "minimap", stage = 1,
        read = function()
            local minimap = import('/lua/ui/game/minimap.lua')
            if not minimap.controls.displayGroup then return nil end
            -- (a hidden interface hides it too: then its own toggle's word, which the profile keeps)
            if Gamemain().gameUIHidden then return import('/lua/user/prefs.lua').GetFromCurrentProfile('stratview') and true or false end
            return minimap.GetMinimapState() and true or false
        end,
        put = function(shown)
            local minimap = import('/lua/ui/game/minimap.lua')
            if (minimap.GetMinimapState() and true or false) ~= shown then minimap.ToggleMinimap() end
        end},
    {name = "chat recipient", stage = 1,
        read = function() return Chat().Recipient() end,
        put = function(to) import('/lua/ui/game/chat/ChatController.lua').SetRecipient(to) end},
    {name = "chat pinned", stage = 1,
        read = function() return Chat().Pinned() and true or false end,
        put = function(pinned) import('/lua/ui/game/chat/ChatController.lua').SetPinned(pinned) end},
    {name = "chat log", stage = 1,
        read = function()
            -- (its last 200 lines, without what the window works out again: their wrapping)
            local all, lines = Chat().History(), {}
            for i = math.max(1, table.getn(all) - 199), table.getn(all) do
                local line = {}
                for field, value in all[i] do
                    if field ~= 'WrappedText' then line[field] = value end
                end
                table.insert(lines, line)
            end
            return lines
        end,
        put = function(lines)
            if not lines[1] then return end
            local model = Chat()
            local all = {}
            for _, line in lines do table.insert(all, line) end
            for _, line in model.History() do table.insert(all, line) end  -- (what came since the load, after them)
            -- (the feed beside the window shows the lines that are new: told first that these are not)
            GetFrame(0):ApplyFunction(function(control)
                if control.LastHistoryLength and control.OnHistoryChanged then control.LastHistoryLength = table.getn(all) end
            end)
            model.History:Set(all)
        end,
        -- (the saved lines first; lines that came since the load may follow)
        same = function(saved, now)
            if table.getn(now) < table.getn(saved) then return false end
            for i, line in saved do
                if line.Text ~= now[i].Text or line.Name ~= now[i].Name then return false end
            end
            return true
        end,
        text = function(lines) return table.getn(lines) .. " lines" end},
    {name = "selection", stage = 1,
        read = function()
            local ids = {}
            for _, unit in GetSelectedUnits() or {} do table.insert(ids, unit:GetEntityId()) end
            table.sort(ids)
            return ids
        end,
        -- (a campaign's screen shows at its first frame: the units come with the first beat's news)
        wait = function(ids)
            for i = 1, 60 do
                if not ids[1] or Part("screen's selection", function() return GetUnitById(ids[1]) end) then return end
                WaitFrames(1)
            end
        end,
        put = function(ids)
            local units = {}
            for _, id in ids do
                local unit = GetUnitById(id)
                if unit and not unit:IsDead() then table.insert(units, unit) end
            end
            -- (selected before the save: the game's first-selection habits, a factory's repeat build when the option
            -- says so, are an order to the simulation, and the flag is not kept by a save)
            for _, unit in units do unit.HasBeenSelected = true end
            if units[1] then SelectUnits(units) end
        end},
    -- (the construction panel's tab: construction, selection or enhancement; the tab in it, as t1 or LCH; its scroll)
    {name = "construction panel", stage = 2,
        read = function()
            local c = import('/lua/ui/game/construction.lua').controls
            if not c.constructionTab or not (GetSelectedUnits() or {})[1] then return false end
            local tab, nested = false, false
            for _, id in {'construction', 'selection', 'enhancement'} do
                if c[id .. 'Tab'] and not IsDestroyed(c[id .. 'Tab']) and c[id .. 'Tab']:IsChecked() then tab = id end
            end
            for _, t in c.tabs or {} do
                if not IsDestroyed(t) and t:IsChecked() then nested = t.ID end
            end
            return {tab = tab, nested = nested, scroll = c.choices and c.choices.top or 1}
        end,
        put = function(saved)
            -- (a player who clicked in the meantime may have nothing selected: the panel's lists are empty then)
            if not saved or not (GetSelectedUnits() or {})[1] then return end
            local c = import('/lua/ui/game/construction.lua').controls
            local tab = saved.tab and c[saved.tab .. 'Tab']
            if tab and not IsDestroyed(tab) and not tab:IsChecked() and not tab:IsDisabled() then tab:SetCheck(true) end
            for _, t in c.tabs or {} do
                if t.ID == saved.nested and not IsDestroyed(t) and not t:IsChecked() and not t:IsDisabled() then t:SetCheck(true) end
            end
            if c.choices and saved.scroll ~= c.choices.top then c.choices:ScrollLines(saved.scroll - c.choices.top) end
        end},
    -- (an order's button or a building in hand: as a key starts it; a build template's, a cheat's or a mod's own with
    -- its function is not kept)
    {name = "command mode", stage = 2,
        read = function()
            local mode = import('/lua/ui/game/commandmode.lua').GetCommandMode()
            local kind, data = mode[1], mode[2]
            if kind ~= 'order' and kind ~= 'build' and kind ~= 'buildanchored' then return false end
            if type(data) ~= 'table' or type(data.name) ~= 'string' or data.callback or data.cheat then return false end
            if kind ~= 'order' and table.getn(GetActiveBuildTemplate() or {}) > 0 then return false end
            local kept = {mode = kind}
            for _, field in {'name', 'AbilityName', 'TaskName', 'Cursor'} do
                if type(data[field]) == 'string' then kept[field] = data[field] end
            end
            return kept
        end,
        put = function(saved)
            if not saved or not (GetSelectedUnits() or {})[1] then return end
            local data = {}
            for field, value in saved do
                if field ~= 'mode' then data[field] = value end
            end
            import('/lua/ui/game/commandmode.lua').StartCommandMode(saved.mode, data)
        end},
    -- (collapsed: true; a panel the game has not made, as the score in a campaign, is left out)
    {name = "panels collapsed", stage = 3,
        -- (the control groups come back half a second after the load's first beat (Restore): a campaign's screen shows
        -- before them; their panel is waited for, at most 2 s, when the save had it collapsed)
        wait = function(saved)
            if not saved or saved['control groups'] ~= true then return end
            local from = GetSystemTimeSeconds()
            while GetSystemTimeSeconds() - from < 2 do
                if Part("screen's control groups", function()
                    return not table.empty(import('/lua/ui/game/controlgroups.lua').controls.groups or {})
                end) then return end
                WaitFrames(1)
            end
        end,
        read = function()
            local collapsed = {}
            for _, p in panels do
                collapsed[p.name] = Part("screen's " .. p.name .. " panel", function()
                    local m, c = Panel(p)
                    if c then return Arrow(c.collapseArrow) end
                end)
            end
            return collapsed
        end,
        put = function(saved)
            for _, p in panels do
                local want = saved[p.name]
                if want ~= nil then Part("screen's " .. p.name .. " panel", function()
                    local m, c = Panel(p)
                    if c and Arrow(c.collapseArrow) ~= want and (not p.ready or p.ready(m)) then
                        p.toggle(m, want)
                        c.collapseArrow:SetCheck(want, true)  -- (the menu's own toggle leaves its arrow when it opens)
                    end
                end) end
            end
        end},
    {name = "idle units list", stage = 3,
        read = function()
            local avatars = import('/lua/ui/game/avatars.lua')
            for _, id in {'engineer', 'factory'} do
                local check = avatars.GetCheck(id)
                if check and not IsDestroyed(check) and check:IsChecked() then return id end
            end
            return false
        end,
        -- (its tab comes with the first beats that find idle units)
        wait = function(id)
            if not id then return end
            for i = 1, 120 do
                if Part("screen's idle units list", function() return import('/lua/ui/game/avatars.lua').GetCheck(id) end) then return end
                WaitFrames(1)
            end
        end,
        put = function(id)
            local check = id and import('/lua/ui/game/avatars.lua').GetCheck(id)
            if check and not check:IsChecked() then check:SetCheck(true) end
        end},
    {name = "the interface hidden", stage = 4,
        -- (hidden by the player, not by the opening, a film, or the game's start)
        read = function()
            local gamemain = Gamemain()
            return gamemain.gameUIHidden and gamemain.RemasterScreenShown and not gamemain.IsNISMode() and true or false
        end,
        put = function(hidden)
            if hidden and not Gamemain().gameUIHidden then Gamemain().HideGameUI('on') end
        end},
}
-- (without FAF the game has neither FAF's chat nor its reclaim labels: those items are not there to keep)
for i = table.getn(screenItems), 1, -1 do
    local name = screenItems[i].name
    if string.find(name, "^chat ") and not DiskGetFileInfo('/lua/ui/game/chat/chatmodel.lua')
        or name == "reclaim labels" and not DiskGetFileInfo('/lua/ui/game/reclaim.lua') then
        table.remove(screenItems, i)
    end
end

local function Text(value)
    if type(value) ~= 'table' then return value == nil and "nothing" or tostring(value) end
    local parts = {}
    for k, v in value do table.insert(parts, (type(k) == 'number' and "" or tostring(k) .. "=") .. Text(v)) end
    table.sort(parts)
    return "{" .. table.concat(parts, " ") .. "}"
end

local function Screen()
    local screen = {}
    for _, item in screenItems do screen[item.name] = Part("screen's " .. item.name, item.read) end
    return screen
end

-- What the check found, for the tests: checked once it has run, differs the items that did not come back
ScreenCheck = {checked = false, differs = 0}

-- A watcher's loaded game, saved as he looked through an army's eyes (GitHub issue 35, 2026-12-27): FAF's score list
-- adds its Observer row, the way back to seeing every army, only on a beat without a focus army, so in such a game it
-- never came. The view starts without one under the load's cover, until the row is there, and then goes to the saved
-- army. (The plain game's list has that row in replays alone.) At most 3 s, should there be no score list.
local rowComing = false
local function WatchersRow()
    local army = GetFocusArmy()
    if army < 1 or not rawget(_G, 'moho64ui_Watching') or not moho64ui_Watching() then return end
    if not DiskGetFileInfo('/lua/ui/game/chat/chatmodel.lua') then return end
    local function There()
        for _, line in import('/lua/ui/game/score.lua').controls.armyLines or {} do
            if line.armyID == 0 then return true end
        end
    end
    rowComing = true
    SetFocusArmy(-1)
    ForkThread(function()
        local from = GetSystemTimeSeconds()
        while GetSystemTimeSeconds() - from < 3 and not Part("score list", There) do WaitFrames(1) end
        SetFocusArmy(army)
        while GetSystemTimeSeconds() - from < 4 and GetFocusArmy() ~= army do WaitFrames(1) end
        rowComing = false
        LOG("FA Remastered: a watcher's loaded game looks through army " .. GetFocusArmy() .. " again")
    end)
end

local screen = false  -- (a loaded game's, until it is put back)
local function PutScreenBack(saved)
    while rowComing do WaitFrames(1) end  -- (a new focus army empties the selection)
    local from = GetSystemTimeSeconds()
    for stage = 1, 4 do
        if stage == 2 then WaitFrames(3) end  -- (the selection told to the panels, which build their tabs)
        if stage >= 3 then Settle() end
        for _, item in screenItems do
            local value = saved[item.name]
            if item.stage == stage and value ~= nil then
                if item.wait then item.wait(value) end
                Part("screen's " .. item.name, function() item.put(value) end)
            end
        end
    end
    WaitSeconds(math.max(0, 1.5 - (GetSystemTimeSeconds() - from)))
    local differs = 0
    for _, item in screenItems do
        local was = saved[item.name]
        if was ~= nil then
            local now = Part("screen's " .. item.name, item.read)
            local same = (item.same and now ~= nil) and item.same(was, now) or (not item.same and Text(was) == Text(now))
            if not same then
                differs = differs + 1
                local text = item.text or Text
                LOG("FA Remastered: the screen after the load: " .. item.name .. " saved " .. text(was) .. ", now " .. (now == nil and "nothing" or text(now)))
            end
        end
    end
    ScreenCheck.checked, ScreenCheck.differs = true, differs
    LOG("FA Remastered: a loaded game's screen is back (" .. differs .. " of its items differ)")
end

-- The game's screen is first shown (gamemain.lua's hook): a loaded game's goes back as it was saved
function ScreenShown()
    if not screen then return end
    local saved = screen
    screen = false
    ForkThread(PutScreenBack, saved)
end

-- The file a running game is kept in as the program has to close (the graphics card is lost for good); nil for one that
-- is over, a replay, or a game of several players. One file: the next such game takes its place.
function RescueFile()
    if SessionIsReplay() or SessionIsMultiplayer() or SessionIsGameOver() then return nil end
    local campaign = import('/lua/ui/campaign/campaignmanager.lua').campaignMode
    return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, LOC("Rescued Game"), campaign and 'CampaignSave' or 'SaveGame')
end

function Collect()
    local state = {camera = GetCamera('WorldCamera'):SaveSettings()}
    -- (each part by itself, 2026-12-24: a mod's own selection.lua or objectives2.lua without one of these cost the save all of them)
    state.groups = Part("groups", function()
        local groups = {}
        for name, units in import('/lua/ui/game/selection.lua').selectionSets do
            local ids = {}
            for key, value in units do  -- (FAF keeps a group by unit, the plain game as a list)
                local unit = type(key) == 'number' and value or key
                if not unit:IsDead() then table.insert(ids, unit:GetEntityId()) end
            end
            if ids[1] then groups[name] = ids end
        end
        return groups
    end) or {}
    state.movie = rawget(_G, 'moho64ui_keptMovie')
    state.objectives = Part("objectives", function()
        local objectives = {}
        for tag, objective in import('/lua/ui/game/objectives2.lua').GetCurrentObjectiveTable() do
            objectives[tag] = {StartTime = objective.StartTime, EndTime = objective.EndTime}
        end
        return objectives
    end) or {}
    local timer = rawget(_G, 'moho64ui_keptTimer')
    if timer then
        local left = timer.left - (GameTick() - timer.at) / 10
        if left > 0 then state.timer = left end
    end
    state.split = Part("split screen", function() return import('/lua/ui/game/borders.lua').mapSplitState and true end)
    state.cameras = Part("cameras", function()  -- (the other views': the split screen's right half, the second window)
        local cameras = {}
        for name, _ in import('/lua/ui/game/worldview.lua').MapControls do
            if name ~= 'WorldCamera' and name ~= 'MiniMap' then cameras[name] = GetCamera(name):SaveSettings() end
        end
        return cameras
    end)
    state.spots = Part("camera spots", function() return import('/lua/usercamera.lua').RemasterSpotsToSave() end)
    state.positions = Part("camera positions", function() return import('/lua/ui/game/zoomslider.lua').RemasterPositionsToSave() end)
    state.repair = Part("repair spots", function() return import('/moho64ui/lua/retreat.lua').ToSave() end)
    state.recall = Part("recall", function() return import('/lua/ui/game/diplomacy.lua').GetCannotRequestRecallReason() end)
    state.music = Part("music", function() return import('/lua/usermusic.lua').RemasterMusicToSave() end)
    state.screen = Screen()
    return rawget(_G, 'moho64ui_keptSync') or {}, state
end

local camera, cameras = false, {}

-- (the cameras again once FAF's opening has run: gamemain.lua's StartupSequence)
function RestoreCamera()
    if camera then GetCamera('WorldCamera'):RestoreSettings(camera) end
    local views = import('/lua/ui/game/worldview.lua').MapControls
    for name, settings in cameras do
        if views[name] then GetCamera(name):RestoreSettings(settings) end
    end
end

-- What the simulation's scripts wait for this interface to finish (Sim::PostLoadSync). A portrait's video the player was
-- hearing is played again from its start and reports itself; any other, and a camera's move, is reported at once.
local waiting, kept = false, false

-- A loaded game's views stay still under the load's cover (the idea of GitHub PR 24 by axisrow, 2026-12-18; ours). The
-- game's OnFirstUpdate lets them take input on the first frame while the cover still hides the world (it begins fading
-- some 1.5 s on), and the split screen's restore makes new views that take it at once: a pointer resting at a full
-- screen's edge, or an arrow key held, took the camera away from the saved one unseen (662 world units measured, to the
-- map's edge). They are let go once the world shows: the cover begins to fade or is gone (the original's cover, not
-- known here: 1.5 s, its own fade's start), at the latest 5 s on; not into a film the game plays (NIS: the game's own),
-- nor when the game's scripts locked them meanwhile (a mission's camera: Sync.LockInput without a film; theirs to undo).
-- A new game is the original's: not held.
local holdViews = false
local function Views()
    local views, list = import('/lua/ui/game/worldview.lua'), {}
    for _, v in {views.viewLeft, views.viewRight} do
        if v and not IsDestroyed(v) then table.insert(list, v) end
    end
    return list
end
local function HoldViews()
    for _, v in Views() do v:LockInput() end
end
function HoldViewsUnderCover()
    if not holdViews then return end
    holdViews = false
    HoldViews()
    -- (a lock or unlock of the game's own during the hold: the last word is theirs)
    local worldview, theirs = import('/lua/ui/game/worldview.lua'), false
    local lock, unlock = worldview.LockInput, worldview.UnlockInput
    worldview.LockInput = function(...) theirs = 'locked' return lock(unpack(arg)) end
    worldview.UnlockInput = function(...) theirs = 'unlocked' return unlock(unpack(arg)) end
    ForkThread(function()
        local from = GetSystemTimeSeconds()
        while true do
            local now = GetSystemTimeSeconds() - from
            local cover = import('/lua/ui/game/gamemain.lua').RemasterCoverControl
            if now >= 5 then break end
            if cover then
                if IsDestroyed(cover) or cover:GetAlpha() < 1 then break end
            elseif now >= 1.5 then break end
            WaitFrames(1)
        end
        worldview.LockInput, worldview.UnlockInput = lock, unlock
        if theirs or import('/lua/ui/game/gamemain.lua').IsNISMode() then
            LOG("FA Remastered: a loaded game's views left to the game (" .. (theirs or "a film") .. ")")
            return
        end
        for _, v in Views() do v:UnlockInput() end
        LOG("FA Remastered: a loaded game's views take input (the world shows, " .. string.format("%.2f", GetSystemTimeSeconds() - from) .. " s)")
    end)
end

local function Answer()
    if not waiting or not kept then return end
    local now, movie = waiting, kept.movie
    waiting = false
    ForkThread(function()
        WaitSeconds(0.5)
        for _, name in now.movies do
            if movie and movie.movie[1] == name then
                movie, moho64ui_keptMovie = nil, movie
                import('/lua/ui/game/missiontext.lua').PlayMFDMovie(moho64ui_keptMovie.movie, moho64ui_keptMovie.text)
            else
                SimCallback({Func = 'OnMovieFinished', Args = name})
            end
        end
        for _, name in now.cameras do SimCallback({Func = 'OnCameraFinish', Args = name}) end
    end)
end

-- The objectives without their announcements ("added", then "completed", for every one since the mission's start)
local objectives = false
local function Objectives()
    if not objectives or not kept then return end
    local panel, news = import('/lua/ui/game/objectives2.lua'), objectives
    objectives = false
    ForkThread(function()
        while not panel.controls.bg do WaitFrames(1) end
        local complete, rest = {}, {}
        for _, update in news.updates do table.insert(update.updateField == 'complete' and complete or rest, update) end
        panel.AddObjectives(news.added, true)
        panel.UpdateObjectivesTable(complete, true)
        for tag, objective in panel.GetCurrentObjectiveTable() do
            if objective.complete == 'complete' or objective.complete == 'failed' then objective.announced = true end
            for field, value in kept.objectives[tag] or {} do objective[field] = value end
        end
        panel.UpdateObjectiveItems(true)
        panel.UpdateObjectivesTable(rest)
    end)
end

function News(sync)
    waiting = sync.RemasterLoaded
    if sync.ObjectivesTable then
        objectives = {added = sync.ObjectivesTable, updates = sync.ObjectivesUpdateTable or {}}
        sync.ObjectivesTable, sync.ObjectivesUpdateTable = nil, nil
        Objectives()
    end
    Answer()
end

function Restore(state)
    kept = state
    holdViews = true
    screen = state.screen or false  -- (put back once the screen shows: ScreenShown)
    ScreenCheck.checked, ScreenCheck.differs = false, 0
    Part("watcher's row", WatchersRow)
    Objectives()
    Answer()
    camera, cameras = state.camera, state.cameras or {}
    if state.split then Part("split screen", function()
        -- (the game's screen starts hidden, its view over the whole window: worldview.lua keeps the view's places until
        -- the screen shows, so they are put back for the split and kept anew after it)
        local views, hidden = import('/lua/ui/game/worldview.lua'), import('/lua/ui/game/gamemain.lua').gameUIHidden
        if hidden then views.Contract() end
        import('/lua/ui/game/borders.lua').SplitMapGroup(true, true)
        if hidden then views.Expand() end
        HoldViews()  -- (the split's new views take input at once: still until the world shows)
    end) end
    RestoreCamera()
    if state.spots then Part("camera spots", function() import('/lua/usercamera.lua').RemasterSpotsFromSave(state.spots) end) end
    if state.positions then Part("camera positions", function() import('/lua/ui/game/zoomslider.lua').RemasterPositionsFromSave(state.positions) end) end
    if state.repair then Part("repair spots", function() import('/moho64ui/lua/retreat.lua').FromSave(state.repair) end) end
    if state.music then Part("music", function() import('/lua/usermusic.lua').RemasterMusicFromSave(state.music) end) end
    -- (why no recall may be asked for: the simulation says it only when it changes. Not over what it has said since the
    -- load, nor the first minutes' wait once that is over: it may have ended in the beats between this state and the
    -- save's, and is not told again)
    if state.recall and not rawget(_G, 'moho64ui_recallTold') then Part("recall", function()
        local times = {}
        doscript('/lua/shared/recallparams.lua', times)
        if state.recall ~= 'gate' or GameTick() < times.PlayerGateCooldown then
            import('/lua/ui/game/diplomacy.lua').SetCannotRequestRecallReason(state.recall)
        end
    end) end
    if state.timer then import('/lua/ui/game/timer.lua').SetTimer(state.timer) end
    ForkThread(function()
        -- (the units are known to the interface from the first beat on)
        WaitSeconds(0.5)
        if SessionIsPaused() then SessionResume() end  -- (saved from the menu, which holds the game)
        local selection = import('/lua/ui/game/selection.lua')
        for name, ids in state.groups do
            local units = {}
            for _, id in ids do
                local unit = GetUnitById(id)
                if unit and not unit:IsDead() then table.insert(units, unit) end
            end
            if units[1] then selection.AddSelectionSet(name, units) end
        end
    end)
end
