-- A loaded game's view stays locked, as the game locked it, until its interface is shown (the hook of worldview.lua and
-- the lines of savedgame.lua's Restore). The game locks the view as it makes the screen (gamemain.lua: CreateUI) and
-- unlocks it at its first frame (OnFirstUpdate), while the interface is still hidden for its opening animations under the
-- loading picture: for those 3.5 seconds the view answered the pointer, unseen, and a pointer that does stand at the edge
-- of a full screen when a game loads (a live window says so at once) slid the camera away before anything was seen.
-- Saved games themselves: ui/tests/saved_game.lua, whose fashion this follows. The case after "--" (/savecase):
--   save:  a live game (--stage setup --session <a game's configuration> --seed 7): at tick 250 the camera put where
--          the screen's edge moves it (in from the map's corner: over the middle, as far out as it goes, it cannot),
--          read; quick-saved as LockTest
--   load:  the front end (--stage frontend --lua ... --game-lua ...): that save loaded with the pointer telling the
--          interface that it lies at the screen's left edge from the load on (moho64ui_MouseMove: a full screen's way,
--          without a window). Until the interface is shown the view is locked and the camera does not move; the view is
--          let go as it is shown, and an arrow key moves the view at once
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
local case = Arg("/savecase") or "save"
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
local function File(name)
    return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, name, "SaveGame")
end
local Game = '/lua/ui/game/'
local function of(name) return import(Game .. name .. '.lua') end

-- (the camera's place as the pointer and the keys would move it: the focus, the zoom, the heading; the pitch is no part of that)
local function Place()
    local s = GetCamera('WorldCamera'):SaveSettings()
    return string.format('%.1f %.1f %.1f %.2f %.4f', s.Focus.x, s.Focus.y, s.Focus.z, s.Zoom, s.Heading)
end
local key = "moho64ui_test_locked_until_shown"

-- The game saved as `name`: the engine's answer once the file is written (InternalSaveGame calls done(worked, error) then;
-- a file of an earlier run is there until then, and cannot be taken away by a script)
local function Save(name)
    local said = false
    InternalSaveGame(File(name), name, function(worked, text) said = tostring(worked) .. " " .. tostring(text) end)
    if not WaitFor(function() return said ~= false end, 2000) then return "no answer" end
    return said
end

if not rawget(_G, 'SessionIsActive') or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(0.5)
        local ok, code, text = LoadSavedGame(File('LockTest'))
        check("the save loads", ok and true or tostring(code) .. " " .. tostring(text), true)
        if not ok then return Finish() end
        WaitSeconds(90)
        LOG("TEST FAIL the main menu was not left for the loaded game")
        Finish()
    end)
    return
end

if rawget(_G, 'moho64ui_loadedGame') then
    ForkThread(function()
        local gamemain, worldview = of('gamemain'), of('worldview')
        ConExecute("ui_ScreenEdgeScrollView 1")
        moho64ui_EdgeScroll(true)
        moho64ui_MouseMove(0, 500)  -- (the pointer lies at the screen's left edge from now on)
        local saved = GetPreference(key)
        check("the camera before the save is kept", saved ~= nil, true)
        if not saved then return Finish() end
        -- Under the loading picture, until the interface is shown, the view is locked as the game locked it: the pointer at
        -- the edge moves nothing there.
        local moved, locked = false, true
        while gamemain.gameUIHidden do
            if Place() ~= saved then moved = true end
            locked = locked and worldview.IsInputLocked()
            WaitFrames(1)
        end
        moho64ui_MouseMove(600, 400)  -- (the pointer leaves the edge as the interface is shown)
        check("the view is locked until the interface is shown", locked, true)
        check("the camera does not move under the loading picture", moved, false)
        check("the view is let go as the interface is shown", WaitFor(function() return not worldview.IsInputLocked() end, 60), true)
        -- nothing waits for the mouse once the interface is shown: the keys work at once
        -- (the engine keeps a key down only while its window is in front, KeyIsDown: this is a check of the view's lock, not of
        -- where the player is. The key down for the engine false with the window said to be in front: the window left the front
        -- while the arrow was held, or a control with the keyboard focus blocks keys.)
        moho64ui_WindowFocus(true)
        local before = Place()
        ConExecute("ui_ArrowKeysScrollView 1")
        moho64ui_Key(316, nil, "down")
        local arrowMoved = WaitFor(function() return Place() ~= before end, 300)
        local state = string.format("the key down for the engine %s, the view locked %s, Alt %s, the game's speed %s, paused %s",
            tostring(IsKeyDown(316)), tostring(worldview.IsInputLocked()), tostring(IsKeyDown(309)), tostring(GetGameSpeed()), tostring(SessionIsPaused()))
        moho64ui_Key(316, nil, "up")
        check("an arrow key moves the view (" .. state .. ")", arrowMoved, true)
        Finish()
    end)
    return
end

ForkThread(function()
    local gamemain = of('gamemain')
    ConExecute("ui_ScreenEdgeScrollView 0")  -- (run in a window, where the pointer at its edge would scroll the camera)
    ConExecute("ui_ArrowKeysScrollView 0")
    Tick(250)
    WaitFor(function() return not gamemain.gameUIHidden end, 3000)  -- (the opening's end)
    -- in from the map's corner, where the screen's edge moves the camera (at the start's distance, over the middle, it cannot)
    local camera = GetCamera('WorldCamera')
    local s = camera:SaveSettings()
    s.Zoom = 25
    s.Focus = Vector(s.Focus.x - 120, s.Focus.y, s.Focus.z - 120)
    camera:RestoreSettings(s)
    WaitSeconds(0.5)
    SetPreference(key, Place())
    local said = Save('LockTest')
    LOG("TEST note the save: " .. said)
    check("the save is written", string.find(said, "^true") ~= nil, true)
    Finish()
end)
