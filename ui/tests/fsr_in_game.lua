-- FSR 3 (Temporal Upscaling) and Frame Generation switched in a running game (Chris's test of 2026-12-03, for_ui.md
-- item 4: FSR switched off in a game "does nothing", and the tip's "kept on until the next map" read as broken). The
-- picture's anti-aliasing (its samples a pixel) is taken when its map opens and the two are drawn only at one sample, so
-- a switch that needs the other samples takes effect from the next game (GameSession's SetScene; the renderer's
-- gSceneSamples must not change while a world lives). The Remastered tab's two rows now say so in the choice itself:
-- "Off from the next game" / "On from the next game" (options.lua RemasterTemporalStates, from the host's
-- moho64ui_TemporalWaits), the plain Off and On where a switch shows at once and outside a game.
--   /fsrcase on    (the test preferences: FSR 3 on, Anti-Aliasing 4: a picture of one sample) FSR 3's Off waits, its On
--                  and Frame Generation's both choices show at once; switched off it stays drawn, and the row says so
--   /fsrcase off   (FSR 3 off in the preferences: a picture of 4 samples) the On of both waits
-- The Options dialog is opened on the Remastered tab and the row's shown text read too, and its width held to the box.
-- Run in a launched game, WITH the world's picture: session_ai_cheats.lua, seed 7, --frames 1500; the case "off" with a
-- copy of the test preferences whose remaster_temporal_upscale is 0.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local case = (GetCommandLineArg("/fsrcase", 1) or {})[1] or "on"
local O = import('/lua/options/options.lua')
local Dialog = import('/lua/ui/dialogs/options.lua')
local optionslogic = import('/lua/options/optionslogic.lua')

local function States(key)
    for _, item in O.options.remaster.items do
        if item.key == key then
            local s = item.custom.states
            return LOC(s[1].text) .. " | " .. LOC(s[2].text)
        end
    end
end
local OFF, ON = LOC("<LOC _Off>"), LOC("<LOC _On>")

ForkThread(function()
    WaitSeconds(4)
    local looks = moho64ui_Looks()
    check("in a game", SessionIsActive() and true or false, true)
    check("the player's Anti-Aliasing asks 4 samples", looks.sceneSamples, 4)
    if case == "on" then
        check("FSR 3 on: the picture drawn at one sample", looks.pictureSamples .. " " .. tostring(looks.temporalUpscale), "1 true")
        check("FSR 3 switched off would wait for the next game", moho64ui_TemporalWaits("upscale"), "off")
        check("Frame Generation switched either way shows at once", moho64ui_TemporalWaits("frames"), nil)
        check("FSR 3's choices say it", States('remaster_temporal_upscale'), "Off from the next game | " .. ON)
        check("Frame Generation's are plain", States('remaster_frame_generation'), OFF .. " | " .. ON)
    else
        check("FSR 3 off: the picture drawn at 4 samples", looks.pictureSamples .. " " .. tostring(looks.temporalUpscale), "4 false")
        check("FSR 3 switched on would wait for the next game", moho64ui_TemporalWaits("upscale"), "on")
        check("Frame Generation too", moho64ui_TemporalWaits("frames"), "on")
        check("FSR 3's choices say it", States('remaster_temporal_upscale'), OFF .. " | On from the next game")
        check("Frame Generation's too", States('remaster_frame_generation'), OFF .. " | On from the next game")
    end

    -- the Options dialog on the Remastered tab: the row shows the choice made, in the box
    Dialog.CreateDialog(GetFrame(0))
    local buttons = Dialog.RemasterOptionsTabButtons(GetFrame(0))
    for _, b in buttons do
        if b.tabData == O.options.remaster then b:OnClick() end
    end
    WaitSeconds(0.3)
    local item = optionslogic.FindOptionItem('remaster_temporal_upscale')
    local combo = item and item.control
    local function Shown() return combo and combo._text and combo._text:GetText() end
    if case == "on" then
        check("the row shows On", Shown(), ON)
        -- chosen Off as a click chooses it, then Apply: the program's choice is off, the picture keeps FSR 3 on
        for index, k in combo.keyMap do
            if k == 0 then
                combo:SetItem(index)
                combo:OnClick(index, nil)
            end
        end
        WaitSeconds(0.2)
        check("chosen Off: the row says from the next game", Shown(), "Off from the next game")
    else
        check("the row shows Off", Shown(), OFF)
        for index, k in combo.keyMap do
            if k == 1 then
                combo:SetItem(index)
                combo:OnClick(index, nil)
            end
        end
        WaitSeconds(0.2)
        check("chosen On: the row says from the next game", Shown(), "On from the next game")
    end
    local text = Shown() or ""
    local advance = combo and combo._text:GetStringAdvance(text) or 9999
    LOG(string.format("TEST note fsr row: '%s' %d wide in a box of %d", text, advance, combo and combo.Width() or -1))
    check("the text fits its box (" .. advance .. " of " .. (combo and combo.Width() or -1) .. ")", combo ~= nil and advance <= combo.Width() - 10, true)
    -- (with "-- /fsrshow 1" the dialog stays open with the choice made, for a picture: --screenshot)
    if ((GetCommandLineArg("/fsrshow", 1) or {})[1]) == "1" then
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    -- OK: the choice is the program's (the row's set), the picture keeps what it was drawn with until the next game
    local ok = false
    GetFrame(0):ApplyFunction(function(control)
        if not ok and control.label and control.label.GetText and control.label:GetText() == LOC("<LOC _Ok>") and control.OnClick then ok = control end
    end)
    check("the dialog's OK is found", ok ~= false, true)
    if ok then ok:OnClick() end
    WaitSeconds(0.5)
    looks = moho64ui_Looks()
    if case == "on" then
        check("after OK the program's FSR 3 is off", looks.temporalUpscale, false)
        check("the choice's samples are 4 (from the next game), the picture's still one", looks.samplesDrawn .. " " .. looks.pictureSamples, "4 1")
        check("the switch still waits for the next game (the picture keeps FSR 3)", moho64ui_TemporalWaits("upscale"), "off")
        check("Frame Generation's choices still show at once (it is not drawn)", moho64ui_TemporalWaits("frames"), nil)
        ConExecute("remaster_temporal_upscale 1")  -- (as the test preferences had it)
    else
        check("after OK the program's FSR 3 is on, the picture's still 4 samples", tostring(looks.temporalUpscale) .. " " .. looks.pictureSamples, "true 4")
        check("the switch still waits for the next game (the picture has 4 samples)", moho64ui_TemporalWaits("upscale"), "on")
        ConExecute("remaster_temporal_upscale 0")
    end
    LOG("TEST done: " .. failed .. " failed")
end)
