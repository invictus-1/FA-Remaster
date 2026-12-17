-- Saved games (ours: docs/ui-saveload.md). The case after "--" (/savecase):
--   save:     a live game (--stage setup --session session_ai.lua --seed 7): at tick 300 two control groups, the camera
--             moved, FAF's quick save; the game goes on to tick 900
--             (also: the screen split with the right view elsewhere, a camera spot, the battle's music)
--   load:     the front end (--stage frontend --lua ... --game-lua ...): the quick save loaded; the groups and the
--             camera are back, the tick went on; played to tick 900
--   ingame:   another live game (seed 8): at tick 100 FAF's quick load; then as load
--   replay:   the front end: LastGame (a loaded game's record) played to tick 890
--   dialog:   a live game (seed 8) paused at tick 100, saved through FAF's save dialog, and played on; at tick 200 that
--             save loaded through FAF's load dialog, over the running game, and played to tick 900
--             Before it a save that cannot be written (a folder of its name is in the way) says so
--   blocked:  a live game with MOHO64UI_SAVES=taken (the block of memory is not free): it plays, its Esc menu's Save row
--             is greyed and a quick save says why
--   campaign: the front end: the operation X1CA_002 launched, quick-saved 30 s after its opening film, played on for 60 s
--   mission:  the front end: that save loaded, played on for 60 s
--   refuse:   the front end: a file that is not there, one damaged at its head, one in its middle and one cut short are
--             refused, each with its code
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
local function Arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local case = Arg("/savecase")
local campaign = case == "campaign" or case == "mission"
local last = tonumber(Arg("/savelast") or 900)  -- (a later game: /savelast <tick>, saved 600 before it)
local function Finish()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return cond() and true or false
end
local function Tick(tick) return WaitFor(function() return GameTick() >= tick end, 100000) end
local function File(name, kind)
    return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, name, kind or "SaveGame")
end
local quick = 'QuickSave'
local key = "moho64ui_test_saved_game"

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(0.5)
        if case == "load" or case == "mission" then
            local ok, code, text = LoadSavedGame(File(quick, campaign and "CampaignSave"))
            check("the save loads", ok and true or tostring(code) .. " " .. tostring(text), true)
            if not ok then Finish() end
        elseif case == "replay" then
            check("the loaded game's replay starts", LaunchReplaySession(File("LastGame", "Replay")) and true, true)
        elseif case == "campaign" then
            local s = import("/lua/ui/maputil.lua").LoadScenario("/maps/X1CA_002/X1CA_002_scenario.lua")
            LaunchSinglePlayerSession(import("/lua/singleplayerlaunch.lua").SetupCampaignSession(s, 2, 1,
                {opKey = "X1CA_002", campaignID = "uef", difficulty = 2}, false))
        elseif case == "refuse" then
            for name, want in {none = "CantOpen", headdamaged = "InvalidFormat", damaged = "InvalidFormat", cut = "InvalidFormat"} do
                local ok, code, text = LoadSavedGame(File(name))
                LOG("TEST note " .. name .. ": " .. tostring(code) .. ", " .. tostring(text))
                check(name .. " is refused", ok and true or false, false)
                check(name .. ": its code", code, want)
            end
            Finish()
        end
    end)
    return
end

local function Group(name)
    local ids = {}
    for unit, _ in import('/lua/ui/game/selection.lua').selectionSets[name] or {} do table.insert(ids, unit:GetEntityId()) end
    table.sort(ids)
    return table.concat(ids, " ")
end
local function Camera()
    local s = GetCamera('WorldCamera'):SaveSettings()
    return string.format("%.0f %.0f %.0f", s.Focus[1], s.Focus[3], s.Zoom)
end
-- The split screen's right view, camera spot 3, why no recall may be asked for, the music (its piece and the seconds in it)
local function View(s) return s and string.format("%.0f %.0f %.0f", s.Focus[1], s.Focus[3], s.Zoom) or "none" end
local function Right()
    return import('/lua/ui/game/worldview.lua').viewRight and View(GetCamera('WorldCamera2'):SaveSettings()) or "none"
end
local function Second()  -- (MOHO64UI_HEADS=2: the second window's view)
    return GetNumRootFrames() > 1 and View(GetCamera('CameraHead2'):SaveSettings()) or "none"
end
local function Spot() return View(import('/lua/usercamera.lua').RemasterSpotsToSave()[3]) end
local function Positions()
    local all = {}
    for _, s in import('/lua/ui/game/zoomslider.lua').RemasterPositionsToSave().list do table.insert(all, View(s)) end
    return table.concat(all, ", ")
end
local function Recall() return tostring(import('/lua/ui/game/diplomacy.lua').GetCannotRequestRecallReason()) end
local function Music()
    local m = import('/lua/usermusic.lua').RemasterMusicToSave()
    return (m.battle and "battle " or "quiet ") .. tostring(m.wave), m.seconds or 0
end
-- FAF's save or load dialog as the Esc menu opens it, the name set and OK pressed
local function Dialog(open, name)
    import('/lua/ui/dialogs/saveload.lua')[open](GetFrame(0), nil, "SaveGame")
    WaitFrames(3)
    local picker = false
    GetFrame(0):ApplyFunction(function(control)
        if control.DoSelectBehavior and control.SetFilename then picker = control end
    end)
    check(open .. ": the dialog is open", picker ~= false, true)
    if open == "CreateLoadDialog" then
        check("the save is in the dialog's list", GetSpecialFileInfo(picker:GetProfile(), name, "SaveGame") ~= nil and true, true)
        local sizes = {}
        for _, line in picker._filelistObjects do
            if line.name:GetText() ~= '' then table.insert(sizes, line.name:GetText() .. ": " .. line.size:GetText()) end
        end
        LOG("TEST note sizes: " .. table.concat(sizes, ", "))
        check("each save's size is shown", sizes[1] ~= nil and string.find(sizes[1], ": %d+ MB$") ~= nil, true)
        if Arg("/savepicture") then WaitSeconds(1) return Finish() end
    end
    picker:SetFilename(name)
    picker:DoSelectBehavior()
end
local function Written(file)
    return WaitFor(function()
        local f = io.open(file, "rb")
        if f then f:close() end
        return f ~= nil
    end, 2000)
end
local function Keep()
    local music, seconds = Music()
    LOG("TEST note saved with: right view " .. Right() .. ", second window " .. Second() .. ", spot " .. Spot() .. ", recall " .. Recall() .. ", music " .. music .. " at " .. seconds .. " s")
    SetPreference(key, {second = Second(), positions = Positions(), right = Right(), spot = Spot(), recall = Recall(), music = music, seconds = seconds, tick = GameTick(), one = Group("1"), two = Group("2"), camera = Camera(),
        armies = table.getn(GetArmiesTable().armiesTable), objectives = table.getsize(import('/lua/ui/game/objectives2.lua').GetCurrentObjectiveTable() or {})})
end

ForkThread(function()
    local gamemain = import('/lua/ui/game/gamemain.lua')
    if case == "replay" then
        Tick(890)
        check("the replay played", GameTick() >= 890, true)
        return Finish()
    end
    if rawget(_G, 'moho64ui_loadedGame') then
        local was = GetPreference(key) or {tick = -100}
        if campaign then last = was.tick + 600 end
        Tick(1)
        LOG("TEST note the loaded game is at tick " .. GameTick())
        check("the game goes on from the save", GameTick() >= was.tick and GameTick() < was.tick + 40, true)
        WaitSeconds(1.5)
        check("group 1 is back", Group("1"), was.one)
        check("group 2 is back", Group("2"), was.two)
        check("the camera is back", Camera(), was.camera)
        check("the split screen's right view is back", Right(), was.right)
        if GetNumRootFrames() > 1 then check("the second window's view is back", Second(), was.second) end
        check("the camera spot is the save's", Spot(), was.spot)
        check("the camera positions are the save's", Positions(), was.positions)
        check("why no recall may be asked for", Recall(), was.recall)
        local music, seconds = Music()
        LOG("TEST note the music: " .. music .. " at " .. seconds .. " s, saved at " .. tostring(was.seconds) .. " s")
        check("the same music plays", music, was.music)
        check("it goes on from its place", seconds >= (was.seconds or 0) and seconds < (was.seconds or 0) + 20, true)
        check("the game is not paused", SessionIsPaused(), false)
        check("the armies are known", table.getn(GetArmiesTable().armiesTable), was.armies)
        check("the objectives are back", table.getsize(import('/lua/ui/game/objectives2.lua').GetCurrentObjectiveTable() or {}), was.objectives)
        check("the game's screen shows", WaitFor(function() return not gamemain.gameUIHidden end, 20000), true)
        if was.right ~= "none" then
            local views = import('/lua/ui/game/worldview.lua')
            local left, right, width = views.viewLeft, views.viewRight, GetFrame(0).Width()
            check("then the two views stand side by side", left.Left() < 1 and left.Right() <= right.Left() and right.Left() - left.Right() < 20
                and math.abs(right.Right() - width) < 1 and math.abs(left.Width() - right.Width()) < 2, true)
        end
        check("played on to the end", Tick(last), true)
        return Finish()
    end
    if case == "ingame" then
        Tick(100)
        local ok, code = LoadSavedGame(File("damaged"))
        check("a damaged save does not end the running game", tostring(ok and true or false) .. " " .. tostring(code), "false InvalidFormat")
        Tick(110)
        gamemain.QuickLoad(quick)
        WaitSeconds(20)
        check("the running game was left for the saved one", false, true)
        return Finish()
    end
    if case == "blocked" then
        Tick(100)
        local tabs = import('/lua/ui/game/tabs.lua')
        tabs.BuildContent('main')
        WaitSeconds(1.5)
        check("the Save row is greyed", tabs.controls.contentGroup.Buttons[1]:IsDisabled() and true, true)
        check("the Load row is not", tabs.controls.contentGroup.Buttons[2]:IsDisabled() or false, false)
        check("the reason is the memory's", string.find(moho64ui_SaveBlocked() or "", "memory") ~= nil, true)
        local said = false
        InternalSaveGame(File("Blocked"), "Blocked", function(worked, text) said = tostring(worked) .. " " .. tostring(text) end)
        check("a save says the same", said, "false " .. tostring(moho64ui_SaveBlocked()))
        if Arg("/savepicture") then return Finish() end
        tabs.CollapseWindow()
        check("the game plays on", Tick(300), true)
        return Finish()
    end
    if case == "dialog" then
        Tick(100)
        check("this game can be saved", moho64ui_SaveBlocked(), nil)
        local said = false
        InternalSaveGame(File("In The Way"), "In The Way", function(worked, text) said = tostring(worked) .. " " .. tostring(text) end)
        WaitFor(function() return said end, 2000)
        LOG("TEST note " .. tostring(said))
        check("a save that cannot be written says so", string.find(said or "", "^false The file could not be written into ") ~= nil, true)
        SessionRequestPause()
        WaitSeconds(1)
        check("paused", SessionIsPaused(), true)
        PauseSound("Music", false)
        moho64ui_SoundMix(15000)  -- (the quiet music too goes on from its place)
        PauseSound("Music", true)
        check("the quiet music is 15 s in", ({Music()})[2] > 14, true)
        Keep()
        Dialog("CreateSaveDialog", "Dialog Test")
        check("the paused game is saved", Written(File("Dialog Test")), true)
        WaitSeconds(1)
        check("still paused", SessionIsPaused(), true)
        SessionResume()
        Tick(200)
        Dialog("CreateLoadDialog", "Dialog Test")
        WaitSeconds(20)
        check("the running game was left for the saved one", false, true)
        return Finish()
    end
    if campaign then
        Tick(100)
        WaitFor(function() return not gamemain.IsNISMode() end, 100000)
        LOG("TEST note the opening film is over at tick " .. GameTick())
        Tick(GameTick() + 250)
        last = GameTick() + 650
    else
        Tick(250)
    end
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    WaitFrames(2)
    local units = GetSelectedUnits() or {}
    LOG("TEST note " .. table.getn(units) .. " units selected")
    local selection = import('/lua/ui/game/selection.lua')
    selection.AddSelectionSet("1", units)
    selection.AddSelectionSet("2", {units[1]})
    local camera = GetCamera('WorldCamera')
    local s = camera:SaveSettings()
    s.Zoom = 150
    s.Focus = Vector(s.Focus[1] + 20, s.Focus[2], s.Focus[3] + 10)
    camera:RestoreSettings(s)
    local spots = import('/lua/usercamera.lua')
    if not campaign then
        import('/lua/ui/game/borders.lua').SplitMapGroup(true, true)
        WaitFrames(2)
        s.Zoom = 90
        s.Focus = Vector(s.Focus[1] + 60, s.Focus[2], s.Focus[3] + 40)
        GetCamera('WorldCamera2'):RestoreSettings(s)
        if GetNumRootFrames() > 1 then
            s.Zoom = 70
            s.Focus = Vector(s.Focus[1] - 150, s.Focus[2], s.Focus[3] - 90)
            GetCamera('CameraHead2'):RestoreSettings(s)
            WaitFrames(2)
            check("the second window's view stands elsewhere", Second() ~= "none" and Second() ~= Right(), true)
        end
        spots.SaveCameraPosition(3)
        import('/lua/ui/game/zoomslider.lua').SaveCameraPos()
    end
    Tick(last - 620)
    if not campaign then
        for i = 1, 25 do import('/lua/usermusic.lua').NotifyBattle() end  -- (as a battle's units tell it: its music starts)
        WaitFrames(3)
        moho64ui_SoundMix(27000)  -- (no sound device here: so much of it played)
        check("the battle's music plays", string.sub(Music(), 1, 12), "battle Music")
    end
    Tick(last - 600)
    Keep()
    if last == 900 or campaign then check("group 1 has units", Group("1") ~= "", true) end
    gamemain.QuickSave(quick)
    check("the save is written", Written(File(quick, campaign and "CampaignSave")), true)
    if not campaign then  -- (the profile's spot changes after the save)
        s.Zoom = 60
        GetCamera('WorldCamera'):RestoreSettings(s)
        spots.SaveCameraPosition(3)
        check("the spot is another one now", Spot() ~= (GetPreference(key) or {}).spot, true)
    end
    check("played on after the save", Tick(last), true)
    Finish()
end)
