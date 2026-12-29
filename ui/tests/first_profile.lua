-- The very first start on a PC where the game was never started: no profile. The main menu opens the profile dialog; a
-- profile is created by typing its name, OK closes the dialog and the main menu comes. `-- /kind 2`: on graphics built into the processor (MOHO64UI_CARD_KIND=2) the new profile starts at Low,
-- `-- /kind 1`: at the highest. The preferences: a file with nothing in it but its version.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy of that> --stage frontend --no-world
--            --lua ui/tests/first_profile.lua --frames 900 -- /kind 2
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local kind = (GetCommandLineArg("/kind", 1) or {})[1] or "1"
local Prefs = import("/lua/user/prefs.lua")

-- the buttons that can be clicked now with a given label (looked for under a grid of points: a control has no list of
-- its children in Lua)
local function Buttons(text)
    local found, seen, want = {}, {}, LOC(text)
    local frame = GetFrame(0)
    for y = 4, frame.Height() - 1, 12 do
        for x = 10, frame.Width() - 1, 40 do
            local c = moho64ui_ControlAt(x, y)
            local label = c and c.label
            if label and not seen[c] and label.GetText and label:GetText() == want then
                seen[c] = true
                table.insert(found, c)
            end
        end
    end
    return found
end
local function Click(text)
    local b = Buttons(text)[1]
    if not b then check("a button " .. text, "none", "one") return end
    local x, y = (b.Left() + b.Right()) / 2, (b.Top() + b.Bottom()) / 2
    moho64ui_MouseMove(x, y)
    WaitFrames(1)
    moho64ui_MouseButton("Left", true, x, y)
    moho64ui_MouseButton("Left", false, x, y)
    WaitFrames(3)
end

ForkThread(function()
    WaitFrames(20)
    check("no profile at the start", Prefs.ProfilesExist(), false)
    -- (as main.cpp does it once the graphics device is known: a world may begin behind the dialog)
    local rays = function() return moho64ui_Looks().rayTracing == true or moho64ui_Looks().rayTracing == 1 end
    check("nothing is saved for nobody", import("/moho64ui/lua/firstadvice.lua").StartLow(), false)
    -- (a 4K screen: FSR 3 with Render Scale Quality from the first picture on, options.lua RemasterLargeScreen)
    local width, height = moho64ui_WindowPixels(0)
    local large = width * height >= 7000000
    local function upscaled() local on = moho64ui_Looks().temporalUpscale return on == true or on == 1 end
    WaitSeconds(3)
    local Release = import("/moho64ui/lua/releasenotice.lua")
    check("the first release's word waits for the dialog", Release.State.state, "off")
    check("behind the dialog FSR 3 is on on a 4K screen alone", upscaled(), large)
    check("behind the dialog the looks are Low's only on such graphics", rays(), kind == "1")
    Click("<LOC PROFILE_0004>Create")
    moho64ui_Type("Newcomer")
    WaitFrames(2)
    moho64ui_Key(13)
    WaitFrames(5)
    check("the profile is made", tostring((Prefs.GetCurrentProfile() or {}).Name), "Newcomer")
    Click("<LOC PROFILE_0007>OK")
    local dialog, frames = import("/lua/ui/dialogs/profile.lua"), 0
    while dialog.RemasterPanel and not IsDestroyed(dialog.RemasterPanel) and frames < 200 do
        WaitFrames(1)
        frames = frames + 1
    end
    LOG("TEST note: the dialog went " .. frames .. " frame(s) after the click")
    check("Low is there the moment the dialog has gone", (Prefs.GetFromCurrentProfile('options') or {}).remaster_preset, kind == "1" and 4 or 1)
    WaitSeconds(3)
    check("the dialog has gone", table.getn(Buttons("<LOC PROFILE_0004>Create")), 0)
    check("then the first release's word is up", Release.State.state, "asking")
    Click("<LOC _Ok>")
    check("a click on its OK closes it", Release.State.state, "told")
    WaitFrames(5)
    check("the main menu is there", table.getn(Buttons("<LOC _Skirmish>Skirmish")) > 0, true)
    local options = Prefs.GetFromCurrentProfile('options') or {}
    local low = kind ~= "1"
    check("the new profile's preset", options.remaster_preset, low and 1 or 4)
    check("Render Scale and FSR 3 by the screen", string.format("%.2f", options.remaster_upscale or -1) .. " " .. tostring(options.remaster_temporal_upscale) .. " " .. tostring(upscaled()),
        large and "0.59 1 true" or "1.00 0 false")
    check("noted", tostring(options.remaster_first_start_low), low and kind or "nil")
    check("the looks in force", moho64ui_Looks().rayTracing == true or moho64ui_Looks().rayTracing == 1, not low)
    LOG("TEST done: " .. failed .. " failed")
end)
