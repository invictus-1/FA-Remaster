-- The Remastered tab's Graphics API by system (GitHub issue 27; HasDirect3D12, ui/user/user_state.h): on Windows
-- Direct3D 12 and Vulkan, Direct3D 12 unless chosen; elsewhere Vulkan alone, as the default, and a profile's kept
-- Direct3D 12 counts as Vulkan. Read here: the choice the pictures are made with (moho64ui_Looks().vulkan), not a
-- picture itself; that the renderer draws with Vulkan alone off Windows is render/gfx.cpp Device::Create. The case is told, so that the program's own answer is checked and not believed:
--   windows: on Windows
--   other:   on Linux or a Mac; on Windows with MOHO64UI_NO_D3D12=1
-- In the front end, on a copy of a preferences file:
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --size 1920x1080 --lua ui/tests/graphics_api.lua
--            --frames 900 --log out.log -- /apicase windows|other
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

local KEY = 'remaster_graphics_api'
local case = (GetCommandLineArg("/apicase", 1) or {})[1]
check("a case is named (-- /apicase windows|other)", case == "windows" or case == "other", true)
local windows = case == "windows"

local O = import('/lua/options/options.lua')
local Dialog = import('/lua/ui/dialogs/options.lua')
local optionslogic = import('/lua/options/optionslogic.lua')
local Prefs = import('/lua/user/prefs.lua')
local item = optionslogic.FindOptionItem(KEY)

local function Kept() return (Prefs.GetFromCurrentProfile('options') or {})[KEY] end
local function Keep(value)  -- (as a profile written before has it)
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options[KEY] = value
    Prefs.SetToCurrentProfile('options', options)
end
-- the dialog opened on the Remastered tab: the row's shown text and how many choices it has
local function Shown()
    local buttons = Dialog.RemasterOptionsTabButtons(GetFrame(0))
    for _, b in buttons do
        if b.tabData == O.options.remaster then b:OnClick() end
    end
    WaitSeconds(0.3)
    local combo = item.control
    return combo and combo._text and combo._text:GetText(), combo and table.getsize(combo.keyMap)
end
local function ClickOK()
    local ok = false
    GetFrame(0):ApplyFunction(function(control)
        if not ok and control.label and control.label.GetText and control.OnClick and control.label:GetText() == LOC("<LOC _Ok>") then ok = control end
    end)
    check("the dialog's OK is found", ok ~= false, true)
    if ok then ok:OnClick() end
end
-- the row's value in the command palette
local function InPalette()
    local Palette = import('/moho64ui/lua/palette.lua')
    moho64ui_Key("p", "Ctrl Shift")
    moho64ui_Type("graphics api")
    WaitSeconds(0.2)
    local value = Palette.State.open and "not found" or "the palette did not open"
    for _, row in Palette.State.rows do
        if row.optionKey == KEY then value = row.value end
    end
    moho64ui_Key("p", "Ctrl Shift")
    return value
end

ForkThread(function()
    WaitSeconds(0.5)
    -- what is offered
    local keys = {}
    for _, state in item.custom.states do table.insert(keys, state.key .. " = " .. state.text) end
    check("what is offered", table.concat(keys, ", "), windows and "d3d12 = Direct3D 12, vulkan = Vulkan" or "vulkan = Vulkan")
    check("the default", item.default, windows and 'd3d12' or 'vulkan')
    check("the tip names Direct3D 12 only where there is one", string.find(item.tip, "Direct3D", 1, true) ~= nil, windows)
    check("the tip names Vulkan", string.find(item.tip, "Vulkan", 1, true) ~= nil, true)

    -- each value a profile may have kept: none, d3d12, vulkan
    for _, kept in { "none", "d3d12", "vulkan" } do
        Keep(kept ~= "none" and kept or nil)
        optionslogic.Apply(true)  -- (as the program's start does)
        local vulkan = not windows or kept == "vulkan"
        check("kept " .. kept .. ": drawn with Vulkan", moho64ui_Looks().vulkan, vulkan)
        check("kept " .. kept .. ": in the command palette", InPalette(), vulkan and "Vulkan" or "Direct3D 12")
        Dialog.CreateDialog(GetFrame(0))
        local text, choices = Shown()
        check("kept " .. kept .. ": the row shows it", text, vulkan and "Vulkan" or "Direct3D 12")
        check("kept " .. kept .. ": the choices", choices, windows and 2 or 1)
        -- the dialog closed with OK: the profile's value stands (elsewhere it becomes the one there is)
        ClickOK()
        WaitSeconds(0.3)
        check("kept " .. kept .. ": after OK the profile has", Kept(), vulkan and 'vulkan' or 'd3d12')
        check("kept " .. kept .. ": and it is drawn as before", moho64ui_Looks().vulkan, vulkan)
    end

    -- the settings file: a choice on Windows, written and read there; elsewhere neither, so that a file from there
    -- does not switch a Windows PC to Vulkan, and one from Windows is no value left out
    local File = import('/moho64ui/lua/settingsfile.lua')
    Keep(windows and 'd3d12' or 'vulkan')
    local set = optionslogic.GetCurrent()
    check("the settings file names it on Windows alone", string.find((File.Text(set)), KEY, 1, true) ~= nil, windows)
    for _, value in { 'd3d12', 'vulkan' } do
        local take, counts = File.Sort({ [KEY] = value }, set)
        check("a file with " .. value .. ": taken", take[KEY], windows and value == 'vulkan' and 'vulkan' or nil)
        check("a file with " .. value .. ": left out as unknown or not fitting", counts.unknown + counts.invalid, 0)
    end
    LOG("TEST done: " .. failed .. " failed")
end)
