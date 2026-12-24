-- The pause marks (Chris's test of 2026-12-03, for_ui.md item 2, picture "Pause marks too big.png": "For allie pause
-- marks that should default off with on as an option I shouldn't be able to see ally pause marks take up my entire
-- screen"). Allies' Pause Marks (remaster_allies_pause_marks) is OFF by default: the game's red pause mark on the
-- player's own paused units only; on, on an ally's too (the original's way). The two armies are made allies and each
-- gets six paused extractors beside the player's commander (ui/tests/pause_marks_sim.lua): the player's on the left of
-- it, the ally's on the right. The run ends with the camera where the case says, for the picture (--screenshot):
--   /pausecase far      at full zoom out, the setting as it is (the default: Off)
--   /pausecase near     at a normal zoom (80), the same
--   /pausecase allies   at full zoom out with the option switched on (the default before 2026-12-04)
--   /pausecase alliesnear  at a normal zoom with it on
--   /pausecase row      the Options dialog open on the Remastered tab at Units & Readability, the row's tip shown
-- The mark's size is the renderer's (StrategicIcons::Draw: twice its picture's size in screen pixels at every zoom):
-- the pictures show it, nothing here measures it.
-- Run in a launched game with cheats: session_ai_cheats.lua, seed 7, --frames 1800, WITH the world's picture, and
-- --screenshot <file>.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local case = (GetCommandLineArg("/pausecase", 1) or {})[1] or "far"
local allies = case == "allies" or case == "alliesnear"
local near = case == "near" or case == "alliesnear"

ForkThread(function()
    WaitSeconds(4)
    check("Allies' Pause Marks is off at first (the default)", moho64ui_Looks().alliesPauseMarks, false)
    local O = import('/lua/options/options.lua')
    local default
    for _, item in O.options.remaster.items do
        if item.key == 'remaster_allies_pause_marks' then default = item.default end
    end
    check("its row's default is Off", default, 0)
    if allies then
        ConExecute("remaster_allies_pause_marks 1")
        check("switched on: the allies' units marked too", moho64ui_Looks().alliesPauseMarks, true)
    end

    local cdr = GetArmyAvatars()[1]
    local c = cdr:GetPosition()
    ExecLuaInSim("dofile", "ui/tests/pause_marks_sim.lua")
    ExecLuaInSim("PauseMarksSetup", {c[1], c[3]})
    local waited = 0
    while not IsAlly(1, 2) and waited < 40 do
        WaitSeconds(0.1)
        waited = waited + 1
    end
    check("the two armies are allies", IsAlly(1, 2), true)
    WaitSeconds(1)
    -- the player's own extractors (a kind with the Pause command: the original pauses no other, 0x6a73f0)
    UISelectionByCategory("STRUCTURE MASSEXTRACTION", false, false, false, false)
    local own = GetSelectedUnits() or {}
    local paused = 0
    for _, u in own do
        if GetIsPaused({u}) then paused = paused + 1 end
    end
    SelectUnits(nil)
    check("the player's six extractors are there, paused", table.getn(own) .. " " .. paused, "6 6")

    local cam = GetCamera("WorldCamera")
    if near then
        cam:SnapTo(c, nil, 80)
    else
        cam:SnapTo(c, nil, cam:GetMaxZoom())  -- (as far as the game's camera goes: the whole map)
    end
    WaitSeconds(1)
    if case == "row" then
        local Dialog = import('/lua/ui/dialogs/options.lua')
        local optionslogic = import('/lua/options/optionslogic.lua')
        Dialog.CreateDialog(GetFrame(0))
        for _, b in Dialog.RemasterOptionsTabButtons(GetFrame(0)) do
            if b.tabData == O.options.remaster then b:OnClick() end
        end
        WaitSeconds(0.3)
        local goto = optionslogic.FindOptionItem('remaster_goto_section').control
        for index, k in goto.keyMap do
            if k == 7 then goto:SetItem(index) goto:OnClick(index, nil) end  -- (the seventh section: Units & Readability)
        end
        WaitSeconds(0.3)
        local function Row(key)
            local row = false
            GetFrame(0):ApplyFunction(function(control)
                if not row and control._label and control._label._tipText == (key or 'remaster_allies_pause_marks') and not control:IsHidden() then row = control end
            end)
            return row
        end
        -- (the section's last rows: a few lines further down; the grid places only the rows it shows, so it is
        -- found through the section's first row)
        local any = Row('remaster_unit_detail')
        local grid = any and any:GetParent()
        if grid and grid.ScrollLines then grid:ScrollLines('Vert', 4) end
        WaitSeconds(0.3)
        check("the row is on the page shown", Row() ~= false, true)
        local combo = optionslogic.FindOptionItem('remaster_allies_pause_marks').control
        check("it shows Off", combo and combo._text and combo._text:GetText(), LOC("<LOC _Off>"))
    end
    LOG("TEST note pause marks: case " .. case .. ", the camera's zoom " .. tostring(cam:GetZoom()) .. ", allies' marks " .. tostring(moho64ui_Looks().alliesPauseMarks))
    LOG("TEST done: " .. failed .. " failed")
end)
