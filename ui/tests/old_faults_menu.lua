-- The original's own old faults in its menus, mended (as old_faults.lua; the volumes with FAF too): the lobby's Escape, the
-- Options' Cancel, the briefing's film, the replay's question.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/old_faults_menu.lua --frames 900
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function part(what, does)
    local ended = false
    ForkThread(function() does() ended = true end)
    local last = GetSystemTimeSeconds() + 20
    while not ended and GetSystemTimeSeconds() < last do WaitFrames(1) end
    check(what .. ": to its end", ended, true)
end
local function Walk(control, does)
    if not control or IsDestroyed(control) then return end
    does(control)
    if control.ApplyFunction then control:ApplyFunction(function(c) if c ~= control then does(c) end end) end
end
local function Button(text)
    local found
    Walk(GetFrame(0), function(c)
        if c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) then found = c end
    end)
    return found
end
local Uimain = import("/lua/ui/uimain.lua")
ForkThread(function()
    WaitSeconds(0.5)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end

    part("volumes", function()
        local Dialog, options = import("/lua/ui/dialogs/options.lua"), import("/lua/options/options.lua").options
        local master
        for _, item in options.sound.items do if item.key == "master_volume" then master = item end end
        local gameInit = master.init
        local function Tab(data)
            for _, button in Dialog.RemasterOptionsTabButtons(GetFrame(0)) do
                if button.tabData == data then return button end
            end
        end
        for _, back in {false, true} do
            SetVolume("Global", 0.8)
            Dialog.CreateDialog(GetFrame(0))
            Dialog.SetNewPage(Tab(options.sound))
            master.update(nil, 20)
            check("the tried volume is heard", math.abs(GetVolume("Global") - 0.2) < 0.01, true)
            Dialog.SetNewPage(Tab(options.gameplay))
            if back then Dialog.SetNewPage(Tab(options.sound)) end
            Button("<LOC _Cancel>"):OnClick({Left = true})
            WaitFrames(2)
            check("Cancel gives the old one back, " .. (back and "after a second look" or "from another tab"), math.abs(GetVolume("Global") - 0.8) < 0.01, true)
        end
        check("the option is the game's own again", master.init == gameInit, true)
        -- applied, then Cancel: what was applied stays (each option that is heard or seen while it is moved)
        local Logic = import("/lua/options/optionslogic.lua")
        SetVolume("Global", 0.8)
        Dialog.CreateDialog(GetFrame(0))
        Dialog.SetNewPage(Tab(options.sound))
        local bloom
        for _, item in options.video.items do if item.key == "bloom_intensity" and item.init and item.cancel then bloom = item end end
        if bloom then
            Dialog.SetNewPage(Tab(options.video))
            Logic.SetCurrent({bloom_intensity = 17}, {bloom_intensity = Prefs.GetOption("bloom_intensity")})
                local seen
            local gameExecute = ConExecute
            rawset(_G, "ConExecute", function(line) if string.find(line, "ren_BloomBlurKernelScale") then seen = line end return gameExecute(line) end)
            Dialog.SetNewPage(Tab(options.gameplay))
            Button("<LOC _Cancel>"):OnClick({Left = true})
            rawset(_G, "ConExecute", gameExecute)
            check("Cancel after Apply leaves the bloom that was applied", string.sub(tostring(seen), 1, 28), "ren_BloomBlurKernelScale 1.7")
        else
            Button("<LOC _Cancel>"):OnClick({Left = true})
        end
        WaitFrames(2)
    end)

    part("lobby", function()
        local lobby = import("/lua/ui/lobby/lobby.lua")
        import("/lua/ui/menus/main.lua").CreateUI()
        local menu = import("/lua/ui/menus/main.lua")
        lobby.CreateLobby("None", 0, "Tester", nil, nil, GetFrame(0), function() menu.CreateUI() end)
        lobby.HostGame("Tester's Skirmish", "/maps/SCMP_009/SCMP_009_scenario.lua", true)
        WaitSeconds(0.5)
        Uimain.EscapeHandler()
        WaitSeconds(0.3)
        check("Escape in the lobby asks", Button("<LOC _Yes>") ~= nil, true)
        Button("<LOC _Yes>"):OnClick({Left = true})
        WaitSeconds(0.5)
        check("Escape in the menu asks too", (pcall(Uimain.EscapeHandler)) and Button("<LOC _No>") ~= nil, true)
        if Button("<LOC _No>") then Button("<LOC _No>"):OnClick({Left = true}) end
    end)

    part("briefing", function()
        local Briefing, UIUtil = import("/lua/ui/campaign/operationbriefing.lua"), import("/lua/ui/uiutil.lua")
        local stopped = 0
        local gamePause = _G.PauseVoice
        rawset(_G, "PauseVoice", function(category, pause) stopped = stopped + (pause and 1 or -1) return gamePause(category, pause) end)
        local data = import("/maps/X1CA_001/X1CA_001_operation.lua").operationData
        for _, file in {"nav-back", "nav-end", "small"} do
            local made, gameButton = {}, UIUtil.CreateButtonStd
            UIUtil.CreateButtonStd = function(...)
                local button = gameButton(unpack(arg))
                for _, name in {"nav-pause", "nav-back", "nav-end", "small"} do
                    if string.sub(arg[2], -string.len(name) - 1) == "/" .. name then made[name] = button end
                end
                return button
            end
            Briefing.CreateUI("X1CA_001", data)
            UIUtil.CreateButtonStd = gameButton
            WaitSeconds(0.5)
            local play = made["nav-pause"]
            play.OnClick(play)
            if stopped ~= 1 then play.OnClick(play) end  -- (the film was not loaded yet)
            check("the voice is stopped", stopped, 1)
            made[file]:OnClick({Left = true})
            WaitFrames(2)
            check("and goes on after " .. file, stopped, 0)
            stopped = 0
            if file ~= "small" then made.small:OnClick({Left = true}) end
            WaitSeconds(0.3)
        end
        rawset(_G, "PauseVoice", gamePause)
    end)

    if not DiskGetFileInfo("/lua/version.lua") then part("replay's question", function()
        local actions
        for i = 1, 50 do
            local name, value = debug.getupvalue(import("/lua/ui/game/tabs.lua").BuildContent, i)
            if name == "build" then
                for j = 1, 50 do
                    local inner, table_ = debug.getupvalue(value, j)
                    if inner == "actions" then actions = table_ end
                end
            end
        end
        actions.EndMPGame()
        WaitSeconds(0.2)
        check("it asks", Button("<LOC _No>") ~= nil, true)
        moho64ui_Key(27)
        WaitSeconds(0.2)
        check("Escape is No", Button("<LOC _No>"), nil)
    end) end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
