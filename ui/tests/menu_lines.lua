-- Our lines in the main menu's corners (Report a Problem, Open a Report, the build and What's new): each can be clicked along its
-- whole length on the menu, is gone while a screen the menu opens is up (they stood on the lobby's Back and Launch buttons on a small
-- window), and is back with the menu.
--   moho64ui --files plain|--init <init.lua> --stage frontend --no-world --size 1280x720 --lua ui/tests/menu_lines.lua --frames 3000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local main = import("/lua/ui/menus/main.lua")
local function Reached()  -- (how many of 9 points on each of the three lines are the line's own)
    local n = 0
    for _, line in {main.RemasterMenuReport.link, main.RemasterMenuOpenReport.link, main.RemasterMenuBuild.link} do
        if line and not IsDestroyed(line) then
            for f = 1, 9 do
                if moho64ui_ControlAt(line.Left() + line.Width() * f / 10, (line.Top() + line.Bottom()) / 2) == line then n = n + 1 end
            end
        end
    end
    return n
end
local function Until(does, seconds)
    for i = 1, seconds * 10 do if does() then return true end WaitSeconds(0.1) end
    return false
end
ForkThread(function()
    WaitSeconds(4)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    Prefs.SetToCurrentProfile("MenuTutorialPrompt", true)
    check("on the menu every line can be clicked", Reached(), 27)
    for _, screen in {{"ButtonOptions"}, {"ButtonReplay"}, {"ButtonLAN"}, {"ButtonSkirmish"}} do
        main[screen[1]]()
        WaitSeconds(4)
        check(screen[1] .. ": no line over the screen", Reached(), 0)
        local leave  -- (its own way back)
        GetFrame(0):ApplyFunction(function(c)
            if not IsDestroyed(c) and c.label and c.OnClick and c.label.GetText and not c:IsHidden() then
                local text = c.label:GetText()
                for _, word in {"<LOC _Cancel>", "<LOC _Back>", "<LOC _Back>Back", "<LOC lobui_0204>", "<LOC _Leave>"} do
                    if text ~= "" and string.lower(text) == string.lower(LOC(word)) then leave = c end
                end
            end
        end)
        check(screen[1] .. ": its way back", leave ~= nil, true)
        if leave then leave:OnClick({Left = true}) end
        WaitSeconds(0.5)
        local yes  -- (the lobby asks first)
        GetFrame(0):ApplyFunction(function(c)
            if not IsDestroyed(c) and c.label and c.OnClick and c.label.GetText and not c:IsHidden() and c.label:GetText() == LOC("<LOC _Yes>") then yes = c end
        end)
        if yes then yes:OnClick({Left = true}) end
        check(screen[1] .. " left: the lines are back", Until(function() return Reached() == 27 end, 5), true)
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
