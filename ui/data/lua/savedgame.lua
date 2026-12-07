-- FA Remastered: the interface's part of a saved game (docs/ui-saveload.md). Collect runs as a game is saved, Restore
-- once a loaded game's screen is made. The host keeps both tables in the save's file.

-- What the game's start told the interface (hook/lua/UserSync.lua), given to a loaded game's scripts before its screen;
-- and what only the interface knows: the camera, the control groups, an objective's countdown.
function Collect()
    local state = {camera = GetCamera('WorldCamera'):SaveSettings(), groups = {}}
    for name, units in import('/lua/ui/game/selection.lua').selectionSets do
        local ids = {}
        for unit, _ in units do  -- (FAF keeps a group by unit)
            if not unit:IsDead() then table.insert(ids, unit:GetEntityId()) end
        end
        if ids[1] then state.groups[name] = ids end
    end
    local timer = rawget(_G, 'moho64ui_keptTimer')
    if timer then
        local left = timer.left - (GameTick() - timer.at) / 10
        if left > 0 then state.timer = left end
    end
    return rawget(_G, 'moho64ui_keptSync') or {}, state
end

local camera = false

-- (the camera again once FAF's opening has run: gamemain.lua's StartupSequence)
function RestoreCamera()
    if camera then GetCamera('WorldCamera'):RestoreSettings(camera) end
end

function Restore(state)
    camera = state.camera
    RestoreCamera()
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
