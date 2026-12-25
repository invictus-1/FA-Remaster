-- The panel of the unit under the mouse, for a unit of a civilian army. Its faction is one past the last, so the factions'
-- list gives nil, and the game's Lua answers an index into nil with nil: no icon, no name, no error.
--   a game with a civilian army and cheats (suite: session_ai_cheats.lua, and sessions_plain/cheats.lua without FAF)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function note(what, v) LOG("TEST note " .. what .. ": " .. tostring(v)) end

ForkThread(function()
    WaitSeconds(6)
    local me, civilian = GetFocusArmy(), nil
    for i, a in GetArmiesTable().armiesTable do
        if a.civilian then civilian = i end
    end
    check("a civilian army in the game", civilian ~= nil, true)
    local panel = import("/lua/ui/game/unitview.lua")
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local mine = GetArmyAvatars()[1]
    local at = mine:GetPosition()
    GetCamera("WorldCamera"):SnapTo(at, nil, 60)
    WaitSeconds(0.5)
    local s = view:Project(at)
    moho64ui_MouseMove(math.floor(s.x + view.Left()), math.floor(s.y + view.Top()))
    WaitSeconds(0.3)
    local info = GetRolloverInfo()
    check("the pointer finds a unit", info ~= nil and info.blueprintId ~= nil, true)
    if civilian and info then
        -- the same unit told as the civilians': nothing made, nothing killed, no shield (the line that looks for the icon)
        local told = {}
        for k, v in info do told[k] = v end
        told.armyIndex = civilian - 1
        for _, k in {'massProduced', 'massRequested', 'massConsumed', 'energyProduced', 'energyRequested', 'energyConsumed', 'kills', 'shieldRatio',
                         'tacticalSiloMaxStorageCount', 'nukeSiloMaxStorageCount'} do told[k] = 0 end
        for faction = 3, 5 do  -- (the last one, the civilians' 4, and 5: a neutral army's)
            local game, asked = GetArmiesTable, false
            rawset(_G, 'GetArmiesTable', function()
                local all = game()
                all.armiesTable[civilian].faction = faction
                asked = true
                return all
            end)
            local ok, err = pcall(panel.UpdateWindow, told)
            rawset(_G, 'GetArmiesTable', game)
            check("a civilian's unit under the mouse, faction " .. faction, ok or tostring(err), true)
            check("(the panel asked for the army)", asked, true)
        end
        note("the civilians' faction in this game", GetArmiesTable().armiesTable[civilian].faction)
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitGame()
end)
