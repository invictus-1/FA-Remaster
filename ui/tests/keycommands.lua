-- The game's key actions that are console commands of the engine's own, built 2026-12-11 after every command of FAF's
-- key map had been run once (115 of them; what was missing did nothing at all when its key was pressed):
--   Ctrl-N, rename the selected unit (UI_ShowRenameDialog): what it says with nothing and with two units selected, its
--     box with the name the unit has, the name typed and kept, and sent to the simulation (the info pair CustomName);
--   Ctrl-F, take a screen shot (Dump_Frame): a PNG of the window's size beside the photos, and the console's line;
--   Alt with the arrow keys, the interface's layout and skin (UI_RotateLayout, UI_RotateSkin): on and back;
--   the strategic icons on / off (ui_RenderIcons).
-- In a WINDOW (the screenshot is the window's shown frame, read back by the renderer):
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --window --size 1920x1080 --session <session_ai_cheats.lua>
--            --seed 7 --game-lua ui/tests/keycommands.lua --frames 2000000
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
local said = {}
AddConsoleOutputReciever(function(text) table.insert(said, text) end)
local function heard(part)
    for _, line in said do
        if string.find(line, part, 1, true) then return line end
    end
    return false
end
local ENTER, LEFT, UP, RIGHT, DOWN = 13, 316, 317, 318, 319
local UIUtil = import("/lua/ui/uiutil.lua")
local Prefs = import("/lua/user/prefs.lua")

ForkThread(function()
    while GameTick() < 80 do WaitSeconds(0.1) end
    local waited = 0
    UISelectionByCategory("COMMAND", false, false, false, false)
    while table.getn(GetSelectedUnits() or {}) == 0 and waited < 20 do
        WaitSeconds(0.5)
        waited = waited + 0.5
        UISelectionByCategory("COMMAND", false, false, false, false)
    end
    local acu = (GetSelectedUnits() or {})[1]
    check("the commander is there", acu ~= nil, true)
    if acu then
        -- rename: nothing selected
        SelectUnits(nil)
        WaitSeconds(0.2)
        said = {}
        moho64ui_Key("n", "Ctrl")
        WaitSeconds(0.2)
        check("Ctrl-N with nothing selected says so", heard("must have a unit selected") ~= false, true)
        -- one: the box with the name it has, another typed
        SelectUnits({acu})
        WaitSeconds(0.2)
        acu:SetCustomName("Old Name")
        local box = false
        local make = UIUtil.CreateInputDialog
        UIUtil.CreateInputDialog = function(a, b, c, d, e) box = make(a, b, c, d, e) return box end
        moho64ui_Key("n", "Ctrl")
        WaitSeconds(0.3)
        check("Ctrl-N opens the box", box and box.inputBox ~= nil, true)
        if box then
            check("with the name the unit has", box.inputBox:GetText(), "Old Name")
            box.inputBox:SetText("Big Bertha")
            box.inputBox:AcquireFocus()
            WaitSeconds(0.1)
            moho64ui_Key(ENTER)
            WaitSeconds(0.5)
        end
        UIUtil.CreateInputDialog = make
        check("the name typed is the unit's", acu:GetCustomName(), "Big Bertha")
        WaitSeconds(1.5)
        check("and still is after some beats", acu:GetCustomName(), "Big Bertha")
    end

    -- the layout and the skin, on and back
    SelectUnits(nil)
    moho64ui_MouseMove(20, 700)
    WaitSeconds(0.3)
    local layout, skin = UIUtil.currentLayout, Prefs.GetFromCurrentProfile("skin")
    moho64ui_Key(UP, "Alt")
    WaitSeconds(0.5)
    check("Alt-Up: another layout", UIUtil.currentLayout ~= layout, true)
    LOG("TEST note: layout " .. tostring(layout) .. " -> " .. tostring(UIUtil.currentLayout))
    local view = import("/lua/ui/game/unitview.lua").controls
    check("no empty ability box is left behind", view.bg:GetAlpha() == 0 and view.abilityBG.center:GetAlpha(), 0)
    moho64ui_Key(DOWN, "Alt")
    WaitSeconds(0.5)
    check("Alt-Down: the layout before", UIUtil.currentLayout, layout)
    moho64ui_Key(RIGHT, "Alt")
    WaitSeconds(0.5)
    local other = Prefs.GetFromCurrentProfile("skin")
    check("Alt-Right: another skin", other ~= skin, true)
    LOG("TEST note: skin " .. tostring(skin) .. " -> " .. tostring(other))
    moho64ui_Key(LEFT, "Alt")
    WaitSeconds(0.5)
    check("Alt-Left: the skin before", Prefs.GetFromCurrentProfile("skin"), skin)

    -- the strategic icons' switch
    said = {}
    ConExecute("ui_RenderIcons")
    check("ui_RenderIcons turns off", heard("ui_RenderIcons") ~= false, true)
    LOG("TEST note: " .. tostring(said[1]))
    WaitSeconds(0.2)
    ConExecute("ui_RenderIcons true")

    -- the screen shot
    said = {}
    moho64ui_Key("f", "Ctrl")
    waited = 0
    while not heard("saved") and not heard("could not") and waited < 10 do
        WaitSeconds(0.1)
        waited = waited + 0.1
    end
    local line = heard("Screenshot saved: ") or tostring(said[1])
    LOG("TEST note: " .. line .. string.format(" (after %.1f s)", waited))
    local _, _, path, w, h = string.find(line, "saved: (.+) %((%d+)x(%d+)%)")
    local file = moho64ui_PhotoMode().photo  -- (the last file saved, its whole path)
    local png = path and file and moho64ui_PngInfo(file)
    check("Ctrl-F writes a PNG", png ~= nil and png ~= false, true)
    if png then
        check("of the window's size", png.width .. "x" .. png.height, w .. "x" .. h)
        check("in the folder screenshots, by date and time; the line has no more of the path", string.find(path, "^screenshots/screen_%d%d%d%d%-%d%d%-%d%d_%d%d%-%d%d%-%d%d%.png$") ~= nil, true)
        LOG("TEST note: " .. png.bytes .. " bytes")
    end
    -- a photo and a screen shot at nearly the same time: both are kept, one after the other (the renderer's read,
    -- 2026-12-22: the photo done while the screen shot was still being written ended the program)
    for frames = 0, 5 do
        said = {}
        ConExecute("remaster_photo")
        if frames > 0 then WaitFrames(frames) end
        ConExecute("Dump_Frame")
        waited = 0
        while not (heard("Photo saved") and heard("Screenshot saved")) and not heard("could not") and waited < 20 do
            WaitSeconds(0.1)
            waited = waited + 0.1
        end
        check("a photo, a screen shot " .. frames .. " frame(s) later: both saved", (heard("Photo saved") and heard("Screenshot saved")) ~= false, true)
        for _, one in said do LOG("TEST note: " .. one) end
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
