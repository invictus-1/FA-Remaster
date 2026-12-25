-- Escape in the windows with a list of files (Replay, Load): one press closes them when no name is typed or chosen; a name is
-- taken away first, the next press closes. The menu is up again after each.
--   moho64ui --files plain|--init <init.lua> --stage frontend --no-world --lua ui/tests/file_escape.lua --frames 3000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function Field()
    local found
    GetFrame(0):ApplyFunction(function(c) if not IsDestroyed(c) and c.GetCaretPosition and not c:IsHidden() then found = c end end)
    return found
end
ForkThread(function()
    WaitSeconds(1)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    local Group = import("/lua/maui/group.lua").Group
    local closed = 0
    local function Parent()
        local parent = Group(GetFrame(0))
        import("/lua/maui/layouthelpers.lua").FillParent(parent, GetFrame(0))
        parent.Depth:Set(GetFrame(0):GetTopmostDepth() + 10)
        return parent
    end
    for _, window in {
        {"Replay", function() import("/lua/ui/dialogs/replay.lua").CreateDialog(Parent(), true, function() closed = closed + 1 end) end},
        {"Load", function() import("/lua/ui/dialogs/saveload.lua").CreateLoadDialog(Parent(), function() closed = closed + 1 end) end},
    } do
        for _, name in {"", "a name"} do
            closed = 0
            window[2]()
            WaitSeconds(0.3)
            local field = Field()
            check(window[1] .. ": the name's field", field ~= nil, true)
            if field then
                field:AcquireFocus()
                field:SetText(name)
                if name ~= "" then
                    moho64ui_Key(27)
                    WaitSeconds(0.2)
                    check(window[1] .. ", a name: Escape takes it away", (Field() and Field():GetText()) .. " " .. closed, " 0")
                end
                moho64ui_Key(27)
                WaitSeconds(0.3)
                check(window[1] .. (name ~= "" and ", then" or "") .. ": one Escape closes it", tostring(Field()) .. " " .. closed, "nil 1")
            end
        end
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
