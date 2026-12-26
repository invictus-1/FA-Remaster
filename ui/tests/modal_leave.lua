-- A game or a replay left while the Options are open, which hold the input: back on the main menu a bound key works, and
-- Escape asks about leaving. (The other half of modal_keys.lua; with FAF and without.)
--   moho64ui --own ui/data --files plain (or faf) --stage frontend --no-world --size 1920x1080 --lua ui/tests/modal_leave.lua
--            --lua-again --game-lua ui/tests/modal_leave.lua --frames 20000 -- /replay <a copy>
--   moho64ui ... --stage setup --session <session> --seed 7 (the same --lua, --lua-again and --game-lua; no /replay)
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local UIUtil = import("/lua/ui/uiutil.lua")
UIUtil.testKeyHeard = 0
IN_AddKeyMapTable({ ["F9"] = { action = 'UI_Lua import("/lua/ui/uiutil.lua").testKeyHeard = import("/lua/ui/uiutil.lua").testKeyHeard + 1' } })
local function Bound()
    local before = UIUtil.testKeyHeard
    moho64ui_Key(350)
    WaitSeconds(0.3)
    return UIUtil.testKeyHeard - before
end

if GetCurrentUIState() == "game" then
    ForkThread(function()
        WaitSeconds(8)
        check("in the game a bound key works", Bound(), 1)
        import("/lua/ui/dialogs/options.lua").CreateDialog(GetFrame(0))
        WaitSeconds(2)
        check("behind the Options it does nothing", Bound(), 0)
        LOG("TEST note left with the Options open, failed so far: " .. failed)
        SetPreference("modal_leave", "left")
        ExitGame()
    end)
    return
end

if GetPreference("modal_leave") ~= "left" then
    local file = (GetCommandLineArg("/replay", 1) or {})[1]
    if file then
        ForkThread(function()
            WaitSeconds(3)
            check("the replay starts", LaunchReplaySession(file) and true, true)
        end)
    end
    return
end
ForkThread(function()
    WaitSeconds(6)
    check("nothing holds the input on the menu", GetInputCapture() == nil, true)
    check("a bound key works on the menu", Bound(), 1)
    moho64ui_Key(27)
    WaitSeconds(1)
    check("Escape on the menu asks about leaving", GetInputCapture() ~= nil, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
