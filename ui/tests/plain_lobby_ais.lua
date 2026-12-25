-- The plain game's lobby (no FAF): every computer player of its list chosen in every free slot as the player does it (the slot's list
-- opened, the name clicked): the slot shows the name, whole, the open list lies inside the window, the name has its help text; then
-- all slots emptied again.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/plain_lobby_ais.lua --frames 6000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function upvalue(fn, name)
    for i = 1, 60 do
        local n, v = debug.getupvalue(fn, i)
        if not n then return end
        if n == name then return v end
    end
end
ForkThread(function()
    WaitSeconds(0.3)
    local Prefs = import('/lua/user/prefs.lua')
    if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
    local lobby = import('/lua/ui/lobby/lobby.lua')
    lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
    lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
    WaitSeconds(0.5)
    local GUI
    for _, f in lobby do
        if type(f) == 'function' and not GUI then GUI = upvalue(f, 'GUI') end
    end
    check("the lobby is up", GUI and GUI.slots and true or false, true)
    local Tooltips = import('/lua/ui/help/tooltips.lua').Tooltips
    local types = import('/lua/ui/lobby/aitypes.lua').aitypes
    local screen, wrong, narrow, outside, lacking, tried = GetFrame(0), "", "", "", "", 0
    for slot = 2, 8 do
        for _, ai in types do
            local name = GUI.slots[slot].name
            local at
            for i, key in name.slotKeys do if key == ai.key then at = i end end
            if not at then wrong = wrong .. " " .. slot .. ":" .. ai.key .. "(not in the list)"
            else
                name:HandleEvent({ Type = 'ButtonPress', Modifiers = {} })
                WaitFrames(1)
                if name._dropdown:IsHidden() then wrong = wrong .. " " .. slot .. ":" .. ai.key .. "(list not open)" end
                if name._dropdown.Bottom() > screen.Bottom() + 0.5 or name._dropdown.Right() > screen.Right() + 0.5 then outside = outside .. " " .. slot end
                name._list:OnClick(at - 1)
                WaitFrames(2)
                tried = tried + 1
                local shown = GUI.slots[slot].name._text
                if shown:GetText() ~= LOC(ai.name) then wrong = wrong .. " " .. slot .. ":" .. ai.key .. "=" .. shown:GetText() end
                if shown.TextAdvance() > shown.Width() then narrow = narrow .. " " .. slot .. ":" .. ai.key end
            end
            if slot == 2 then
                local t = Tooltips['aitype_' .. ai.key]
                if not (t and t.title and t.description and t.description ~= "") then lacking = lacking .. " " .. ai.key end
            end
        end
    end
    LOG("TEST note " .. tried .. " choices of " .. table.getn(types) .. " computer players")
    check("each chosen name stands in its slot", wrong, "")
    check("each whole", narrow, "")
    check("each open list lies inside the window", outside, "")
    check("each has its help text", lacking, "")
    for slot = 2, 8 do
        local name = GUI.slots[slot].name
        for i, key in name.slotKeys do
            if key == 'remove' then name:OnClick(i, "") WaitFrames(2) break end
        end
    end
    local left = 0
    for slot = 2, 8 do
        for _, key in GUI.slots[slot].name.slotKeys do if key == 'remove' then left = left + 1 end end
    end
    check("all removed again", left, 0)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
