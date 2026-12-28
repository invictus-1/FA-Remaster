-- A watcher (a player without an army) and his saved game (GitHub issue 35; docs/ui-saveload.md). The case after "--"
-- (/watchcase):
--   save: a live game (--stage setup --session session_watch.lua --seed 7) of computer players and one who only
--         watches: with nothing selected an order's key starts its mode, and a right click ends it; he looks through
--         army 2 and saves
--   load: the front end: that save loaded: army 2's view again, the Observer row in the score list (FAF's), and the way
--         back to seeing every army
--   own:  a live game of the player's own (session_ai.lua): he is no watcher; saved
--   ownload: that save loaded: his own army, no watcher, never without his army's view, and every army's view refused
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
local case = (GetCommandLineArg("/watchcase", 1) or {})[1]
local own = case == "own" or case == "ownload"
local function File()
    return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, 'QuickSave', 'SaveGame')
end
local function Finish()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function WaitFor(cond, seconds)
    local from = GetSystemTimeSeconds()
    while not cond() and GetSystemTimeSeconds() - from < seconds do WaitFrames(1) end
    return cond() and true or false
end
local function Row()
    for _, line in import('/lua/ui/game/score.lua').controls.armyLines or {} do
        if line.armyID == 0 then return true end
    end
    return false
end
local function Mode() return import('/lua/ui/game/commandmode.lua').GetCommandMode()[1] end
local function Click(button)
    moho64ui_MouseMove(640, 300) WaitFrames(4)
    moho64ui_MouseButton(button, true, 640, 300) WaitFrames(2)
    moho64ui_MouseButton(button, false, 640, 300) WaitFrames(6)
end

if not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(1)
        local loaded, code = LoadSavedGame(File())
        check("the save loads", loaded and true or tostring(code), true)
        if not loaded then Finish() end
    end)
    return
end

-- (from the screen's making on: whether the view was ever without an army)
local without = false
ForkThread(function()
    while true do
        if GetFocusArmy() < 1 then without = true end
        WaitFrames(1)
    end
end)
ForkThread(function()
    local gamemain = import('/lua/ui/game/gamemain.lua')
    check("the screen opens", WaitFor(function() return not gamemain.gameUIHidden and gamemain.RemasterScreenShown end, 60), true)
    WaitSeconds(3)
    check("a player who only watches", moho64ui_Watching(), not own)
    if own then
        local army = GetFocusArmy()
        check("his own army's view", army > 0, true)
        check("never without it", without, false)
        ConExecute('SetFocusArmy -1')
        WaitSeconds(1)
        check("every army's view is refused", GetFocusArmy(), army)
        check("no Observer row", Row(), false)
    else
        if case == "load" then
            check("the saved army's view", GetFocusArmy(), 2)
        else
            check("every army's view", GetFocusArmy(), -1)
        end
        check("the Observer row", Row(), true)
        ConExecute('SetFocusArmy -1')
        check("back to every army's view", WaitFor(function() return GetFocusArmy() == -1 end, 3), true)
        ConExecute('StartCommandMode order RULEUCC_Attack')
        WaitFrames(5)
        check("the attack key starts its mode", Mode(), 'order')
        Click('Right')
        check("a right click ends it", Mode(), false)
        ConExecute('SetFocusArmy 1')
        check("another army's view", WaitFor(function() return GetFocusArmy() == 2 end, 3), true)
        ConExecute('StartCommandMode order RULEUCC_Attack')
        WaitFrames(5)
        Click('Right')
        check("a right click ends the mode there too", Mode(), false)
    end
    if case == "save" or case == "own" then
        local done = false
        InternalSaveGame(File(), 'QuickSave', function(worked) done = worked and 'saved' or 'failed' end)
        WaitFor(function() return done end, 20)
        check("the game is saved", done, 'saved')
    end
    Finish()
end)
