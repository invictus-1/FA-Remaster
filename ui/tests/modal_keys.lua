-- An open dialog that holds the input keeps the keys (FA exe 0x7a5083 to 0x7a50a2: the key map does not hear them), with
-- FAF and without: Escape in the Options closes them and asks nothing about leaving, and a key bound to an action does
-- nothing behind them; with the dialog gone both work again.
--   moho64ui --own ui/data --files plain (or faf) --stage frontend --no-world --size 1920x1080 --lua ui/tests/modal_keys.lua --frames 3000
--   moho64ui ... --stage setup --session <session> --seed 7 --no-world --game-lua ui/tests/modal_keys.lua --frames 6000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local UIUtil = import("/lua/ui/uiutil.lua")
local inGame = GetCurrentUIState and GetCurrentUIState() == "game"

local asked, box = 0, nil
local gameQuestion = UIUtil.QuickDialog
UIUtil.QuickDialog = function(parent, text, a, b, c, d, e, f, g, h)
    asked = asked + 1
    LOG("TEST note a question: " .. tostring(LOC(text)))
    box = gameQuestion(parent, text, a, b, c, d, e, f, g, h)
    return box
end
local Options = import("/lua/ui/dialogs/options.lua")
local opened, closed = 0, 0
local gameOptions = Options.CreateDialog
Options.CreateDialog = function(over, leave)
    opened = opened + 1
    return gameOptions(over, function() closed = closed + 1 if leave then leave() end end)
end

UIUtil.testKeyHeard = 0
IN_AddKeyMapTable({ ["F9"] = { action = 'UI_Lua import("/lua/ui/uiutil.lua").testKeyHeard = import("/lua/ui/uiutil.lua").testKeyHeard + 1' } })
local function Bound()  -- F9, bound just now: how often its action ran
    local before = UIUtil.testKeyHeard
    moho64ui_Key(350)
    WaitSeconds(0.3)
    return UIUtil.testKeyHeard - before
end
local function Escape()
    moho64ui_Key(27)
    WaitSeconds(1)
end

-- The main menu's own Options button, by a click where it stands.
local function ClickOptions()
    local word = string.lower(LOC("<LOC _Options>"))
    for y = 100, 1060, 8 do
        for x = 760, 1160, 40 do
            local c = moho64ui_ControlAt(x, y)
            local button = c and (c.label and c or c:GetParent())
            local text = button and button.label and button.label.GetText and button.label:GetText()
            if text and (string.lower(text) == word or string.lower(text) == "options") then
                moho64ui_MouseMove(x, y)
                WaitSeconds(0.2)
                moho64ui_MouseButton("Left", true, x, y)
                moho64ui_MouseButton("Left", false, x, y)
                return true
            end
        end
    end
    return false
end

ForkThread(function()
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    WaitSeconds(6)
    check("a bound key works", Bound(), 1)
    for round = 1, 2 do
        local n = ", time " .. round
        if inGame then Options.CreateDialog(GetFrame(0)) else check("the Options button is there" .. n, ClickOptions(), true) end
        WaitSeconds(3)
        check("the Options are open" .. n, opened .. " " .. closed, round .. " " .. (round - 1))
        check("the bound key does nothing behind them" .. n, Bound(), 0)
        Escape()
        check("Escape closes them" .. n, closed, round)
        check("and asks nothing" .. n, asked, 0)
        WaitSeconds(2)
        check("the bound key works again" .. n, Bound(), 1)
    end
    if not inGame then
        Escape()
        check("Escape on the menu asks about leaving", asked, 1)
        check("and the question stays", box ~= nil and not IsDestroyed(box), true)
        check("the bound key does nothing behind it", Bound(), 0)
        Escape()
        check("Escape there means No", box == nil or IsDestroyed(box), true)
        check("and is not asked twice", asked, 1)
    end
    -- One that is destroyed holds nothing any more, whoever destroyed it; one only hidden still holds the keys, as in the
    -- original (its list, 0x7a4720, is cleared of dead controls alone).
    local over = UIUtil.CreateScreenGroup(GetFrame(0), "modal_keys")
    local held = UIUtil.CreateScreenGroup(over, "held")
    UIUtil.MakeInputModal(held)
    check("a control that holds the input keeps the bound key", Bound(), 0)
    held:Hide()
    check("hidden it keeps it too", Bound(), 0)
    over:Destroy()
    check("gone with its parent, the key works", Bound(), 1)
    held = UIUtil.CreateScreenGroup(GetFrame(0), "held")
    AddInputCapture(held)
    AddInputCapture(held)
    held:Destroy()
    check("put on the list twice and destroyed, the key works", Bound(), 1)
    LOG("TEST done: " .. failed .. " failed")
end)
