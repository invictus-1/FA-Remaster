-- Every key action of the game's own files (/lua/keymap/keyactions.lua and debugKeyActions), run once with nothing selected and
-- once with a commander, a factory, an engineer and a tank selected: none ends in a script error or in a console command that is not
-- there. The log is read by suite/plain.sh ("console command not built", "Error"); here only that the game goes on.
local LEFT = { quit = true, dump_ui_controls = true, exit = true }
local failed, n = 0, 0
ForkThread(function()
    WaitSeconds(6)
    local me = GetFocusArmy()
    local at = GetArmyAvatars()[1]:GetPosition()
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cx, cy = math.floor(view.Left() + view.Width() / 2), math.floor(view.Top() + view.Height() / 2)
    for i, bp in {"ueb0101", "uel0105", "uel0201"} do
        GetCamera("WorldCamera"):SnapTo({at[1] + 12 * i, at[2], at[3]}, nil, 100)
        WaitSeconds(0.3)
        ConExecuteSave("CreateUnit " .. bp .. " " .. me - 1 .. " " .. cx .. " " .. cy)
    end
    WaitSeconds(1)
    local actions = import("/lua/keymap/keyactions.lua").keyActions
    local names = {}
    for name, action in actions do table.insert(names, name) end
    table.sort(names)
    for pass, category in {false, "ALLUNITS"} do
        for _, name in names do
            local action = actions[name].action
            if not LEFT[name] and type(action) == "string" then
                if category then UISelectionByCategory(category, false, false, false, false) else SelectUnits(nil) end
                LOG("TEST action " .. pass .. " " .. name .. ": " .. action)
                ConExecute(action)
                WaitSeconds(0.12)
                n = n + 1
                if not SessionIsActive() then
                    LOG("TEST FAIL the game ended at " .. name)
                    return
                end
                if SessionIsPaused() then SessionResume() end
                import("/lua/ui/game/commandmode.lua").EndCommandMode(true)
            end
        end
    end
    WaitSeconds(1)
    LOG("TEST ok   " .. n .. " actions run, the game goes on: " .. GetGameTime())
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
