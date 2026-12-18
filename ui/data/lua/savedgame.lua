-- FA Remastered: the interface's part of a saved game (docs/ui-saveload.md). Collect runs as a game is saved, Restore
-- once a loaded game's screen is made. The host keeps both tables in the save's file.

-- What the game's start told the interface (hook/lua/UserSync.lua), given to a loaded game's scripts before its screen;
-- and what only the interface knows: the camera, the control groups, an objective's countdown.
-- (from 2026-12-17 on: what a save made before does not have, each part by itself: one that fails, with a mod's script in
-- the place of the game's, costs neither the save's other parts nor a loaded game's)
local function Part(name, func)
    local worked, value = pcall(func)
    if not worked then WARN("FA Remastered: the saved game's " .. name .. ": " .. tostring(value)) end
    return worked and value or nil
end

function Collect()
    local state = {camera = GetCamera('WorldCamera'):SaveSettings(), groups = {}}
    for name, units in import('/lua/ui/game/selection.lua').selectionSets do
        local ids = {}
        for unit, _ in units do  -- (FAF keeps a group by unit)
            if not unit:IsDead() then table.insert(ids, unit:GetEntityId()) end
        end
        if ids[1] then state.groups[name] = ids end
    end
    state.movie = rawget(_G, 'moho64ui_keptMovie')
    state.objectives = {}
    for tag, objective in import('/lua/ui/game/objectives2.lua').GetCurrentObjectiveTable() do
        state.objectives[tag] = {StartTime = objective.StartTime, EndTime = objective.EndTime}
    end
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
    state.recall = Part("recall", function() return import('/lua/ui/game/diplomacy.lua').GetCannotRequestRecallReason() end)
    state.music = Part("music", function() return import('/lua/usermusic.lua').RemasterMusicToSave() end)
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
