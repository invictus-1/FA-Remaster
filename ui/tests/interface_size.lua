-- The interface's size without FAF (ui/maui/ui_scale.h, the option Interface Size): the head's frame in units, the
-- windows drawn larger, set while the options window is open, and the smallest screen's limit. Automatic unless chosen:
-- by the screen's height, 125 % at 1440 lines, 150 % at 2160.
--   moho64ui --files plain --stage setup --size 3840x2160 --lua ui/tests/interface_size.lua --frames 3000 -- /want 150
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function Size() return GetFrame(0).Width() .. "x" .. GetFrame(0).Height() end
local function arg(name) return tonumber((GetCommandLineArg(name, 1) or {})[1]) end
ForkThread(function()
    WaitSeconds(0.3)
    local want, wide, high = arg("/want"), arg("/wide"), arg("/high")
    local _, first = moho64ui_InterfaceScale()
    check("Automatic unless chosen", first, want)
    moho64ui_InterfaceScale(100)
    WaitSeconds(0.2)
    check("100 %: the frame is the window", Size(), wide .. "x" .. high)
    moho64ui_InterfaceScale(0)
    WaitSeconds(0.2)
    local _, has = moho64ui_InterfaceScale()
    check("Automatic by the screen's height", has, want)
    check("the frame in units", Size(), math.floor(wide * 100 / want + 0.5) .. "x" .. math.floor(high * 100 / want + 0.5))
    local options = import('/lua/ui/dialogs/options.lua')
    local item
    for _, i in import('/lua/options/options.lua').options.ui.items do if i.key == 'remaster_interface_size' then item = i end end
    check("the option is on the interface's tab, Automatic unless chosen", item ~= nil and item.default, 0)
    options.CreateDialog(GetFrame(0))
    WaitSeconds(0.3)
    local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
    local spot = Bitmap(GetFrame(0))
    spot:SetSolidColor('ff20c040')
    spot.Left:Set(100) spot.Top:Set(50) spot.Width:Set(40) spot.Height:Set(20)
    spot.Depth:Set(function() return GetFrame(0):GetTopmostDepth() + 1 end)
    AddInputCapture(spot)  -- (the options window keeps the mouse to itself)
    local hits = 0
    spot.HandleEvent = function(self, event) if event.Type == 'ButtonPress' then hits = hits + 1 return true end end
    for _, percent in { 100, 125, 200, 150, 0 } do
        item.set(item.key, percent, false)
        WaitSeconds(0.2)
        local top = math.max(100, math.min(percent == 0 and want or percent, math.floor(wide / 10.24), math.floor(high / 7.68)))
        local _, now = moho64ui_InterfaceScale()
        check(percent .. " %: taken while a window is open", math.abs(now - top) <= 1, true)
        check(percent .. " %: the frame fills the screen", math.abs(GetFrame(0).Width() * now / 100 - wide) < wide / 100, true)
        check(percent .. " %: a bitmap is drawn at its place", moho64ui_PixelAt(120, 60), 'ff20c040')
        check(percent .. " %: and not past its edge", moho64ui_PixelAt(142, 60) ~= 'ff20c040' and moho64ui_PixelAt(98, 60) ~= 'ff20c040', true)
        hits = 0
        moho64ui_MouseMove(120, 60) moho64ui_MouseButton("Left", true, 120, 60) moho64ui_MouseButton("Left", false, 120, 60)
        check(percent .. " %: and hears the mouse", hits, 1)
    end
    RemoveInputCapture(spot)
    spot:Destroy()
    WaitSeconds(0.2)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
