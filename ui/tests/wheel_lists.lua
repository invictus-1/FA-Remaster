-- The mouse wheel over every list and page with a scroll bar, on the main menu and in a game, with FAF and without: over
-- its left, middle and right part, at its top, middle and end, a notch towards the user shows more below and one away
-- goes back (a player without FAF, 2026-12-25: "The mouse wheel doesn't seem to work scrolling in the menus").
--   moho64ui --own ui/data --files plain (or --init <init.lua>) --stage frontend --no-world --size 1920x1080
--            --lua ui/tests/wheel_lists.lua --frames 6000
--   moho64ui ... --stage setup --session <session> --seed 7 --no-world --game-lua ui/tests/wheel_lists.lua --frames 6000
-- A list whose rows all fit is given more of them, or a longer range, first: what is asked here is whether the wheel
-- reaches the list, not how it scrolls (its own functions do that, as under its bar).
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local UIUtil = import("/lua/ui/uiutil.lua")

local bars = {}
local gameBar = UIUtil.CreateVertScrollbarFor
UIUtil.CreateVertScrollbarFor = function(list, a, b, c, d)
    local bar = gameBar(list, a, b, c, d)
    table.insert(bars, { list = list, bar = bar })
    return bar
end

local boxes = {}
local gameQuestion = UIUtil.QuickDialog
UIUtil.QuickDialog = function(parent, text, a, b, c, d, e, f, g, h)
    local box = gameQuestion(parent, text, a, b, c, d, e, f, g, h)
    LOG("TEST note a question: " .. tostring(LOC(text)))
    if box then table.insert(boxes, box) end
    return box
end

local function Values(list) return { list:GetScrollValues("Vert") } end
local function Longer(list)
    local v = Values(list)
    if v[2] - v[1] > v[4] - v[3] + 2 then return "" end
    if list.AddItem and list.GetItemCount then
        for i = 1, 200 do list:AddItem("row " .. i) end
        return " (rows added)"
    end
    local top = 0
    list.GetScrollValues = function() return 0, 50, top, top + 5 end
    list.ScrollSetTop = function(self, axis, to) top = math.max(math.min(math.floor(to), 45), 0) end
    list.ScrollLines = function(self, axis, by) self:ScrollSetTop(axis, top + by) end
    list.IsScrollable = function() return true end
    return " (a longer range)"
end

local function Within(control, list)
    for _ = 1, 60 do
        if control == list then return true end
        if not control then return false end
        control = control:GetParent()
    end
    return false
end

-- Where a list stands: its first row in sight; a plain text list tells scripts nothing (the base class answers 0 to all),
-- so there the row under the mouse, as it names it itself.
local function Stand(list, px, py)
    if not list.GetItemCount then return Values(list)[3] end
    moho64ui_MouseMove(px, py)
    if list.rowUnderMouse == -1 then moho64ui_MouseMove(px, py + 3) end  -- (between two rows)
    return list.rowUnderMouse or -1
end

local function Turn(name, list)
    local longer = Longer(list)
    if list.GetItemCount then
        list:ShowMouseoverItem(true)
        list.OnMouseoverItem = function(self, row) self.rowUnderMouse = row end
    end
    local tried, down, up, step = 0, 0, 0, 0
    local still, other = "", nil
    for _, x in { 0.1, 0.5, 0.9 } do
        for _, y in { 0.04, 0.35, 0.65, 0.96 } do
            local px = math.floor(list.Left() + list.Width() * x)
            local py = math.floor(list.Top() + list.Height() * y)
            moho64ui_MouseMove(px, py)
            -- (another window may lie over a part of it)
            local there = moho64ui_ControlAt(px, py)
            if not Within(there, list) then other = there end
            if Within(there, list) then
                if list.GetItemCount then list:ScrollToTop() else list:ScrollSetTop("Vert", Values(list)[1]) end
                local first = Stand(list, px, py)
                tried = tried + 1
                moho64ui_MouseWheel(px, py, -1)
                local then_ = Stand(list, px, py)
                step = math.max(step, then_ - first)
                if then_ > first then down = down + 1 else still = still .. string.format(" %.0f%%/%.0f%%", x * 100, y * 100) end
                moho64ui_MouseWheel(px, py, 1)
                if then_ > first and Stand(list, px, py) < then_ then up = up + 1 end
            end
        end
    end
    if tried == 0 then
        LOG("TEST note " .. name .. ": nothing of it is in reach of the mouse; there is " .. tostring(other and other.GetName and other:GetName())
            .. " in " .. tostring(other and other:GetParent() and other:GetParent():GetName()))
        return false
    end
    check(name .. longer .. ": the wheel towards the user", down .. " of " .. tried .. (still ~= "" and ", not at" .. still or ""), tried .. " of " .. tried)
    check(name .. ": and away", up, down)
    -- (how far one notch goes: the same as before for a list that had the wheel already, else it is scrolled twice; compared
    -- between two programs' logs, as a script may go more than a line by itself)
    LOG("TEST step " .. name .. ": " .. step)
    return true
end

-- One window: opened in a group of its own, every list in sight tried, and gone again. `least`: how many lists it has;
-- `wait`: seconds until it is filled.
local function Window(name, open, least, close, wait)
    bars = {}
    local parent = UIUtil.CreateScreenGroup(GetFrame(0), "wheel " .. name)
    local ok, why = pcall(open, parent)
    if not ok then check(name .. " opens", tostring(why), true) return end
    WaitSeconds(wait or 1)
    local seen = 0
    for i, b in bars do
        if not IsDestroyed(b.list) and not b.list:IsHidden() and Turn(name .. ", list " .. i, b.list) then seen = seen + 1 end
    end
    check(name .. ": " .. least .. " lists or more", seen >= least, true)
    if close then pcall(close) end
    if not IsDestroyed(parent) then parent:Destroy() end
    WaitSeconds(0.3)
    -- (a window taken away without its own button may leave its hold on the mouse, or a question it asked)
    for _, box in boxes do if not IsDestroyed(box) then box:Destroy() end end
    boxes = {}
    for _ = 1, 10 do
        local held = GetInputCapture()
        if not held then break end
        LOG("TEST note " .. name .. ": the mouse was still held, let go")
        RemoveInputCapture(held)
    end
end

local plain = not DiskGetFileInfo("/lua/version.lua")
local function End() LOG("TEST done: " .. failed .. " failed") end

if GetCurrentUIState and GetCurrentUIState() == "game" then
    ForkThread(function()
        WaitSeconds(6)
        local objectives, log = import("/lua/ui/game/objectivedetail.lua"), import("/lua/ui/game/transmissionlog.lua")
        objectives.SetupObjectiveDetail(import("/lua/ui/game/gamemain.lua").GetStatusCluster and import("/lua/ui/game/gamemain.lua").GetStatusCluster() or GetFrame(0))
        Window("Objectives", function() objectives.ToggleDisplay() end, 2, function() objectives.ToggleDisplay() end)
        -- (made with the game's interface, before this test: made once more)
        Window("Transmission log", function() log.CreateTransmissionLog() log.ToggleTransmissionLog() end, 1, function() log.ToggleTransmissionLog() end)
        End()
    end)
    return
end

ForkThread(function()
    WaitSeconds(5)  -- (the menu stands and has set its own answer to Escape)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end

    local Options = import("/lua/ui/dialogs/options.lua")
    Window("Options", function() Options.CreateDialog(GetFrame(0)) end, 1, function() moho64ui_Key(27) end)
    for i, button in { "gameplay", "video", "ui", "sound" } do
        Window("Options, " .. button, function()
            Options.CreateDialog(GetFrame(0))
            local page = import("/lua/options/options.lua").options[button]
            for _, tab in Options.RemasterOptionsTabButtons(GetFrame(0)) do
                if tab.tabData == page then Options.SetNewPage(tab) end
            end
        end, 1, function() moho64ui_Key(27) end)
    end
    if plain then
        Window("Mods", function(over) import("/lua/ui/dialogs/modmanager.lua").CreateDialog(over, false, function() end) end, 1)
        Window("Unit restrictions", function(over) import("/lua/ui/lobby/restrictedUnitsDlg.lua").CreateDialog(over, {}, function() end, function() end, true) end, 1)
    else
        Window("Mods", function(over) import("/lua/ui/lobby/ModsManager.lua").CreateDialog(over, true, {}, function() end) end, 1)
        Window("Unit manager", function(over)
            import("/lua/ui/lobby/UnitsManager.lua").CreateDialog(over, {}, function() end, function() end, true)
        end, 1, nil, 6)
    end
    Window("Map list", function(over)
        import("/lua/ui/dialogs/mapselect.lua").CreateDialog(function() end, function() end, over, true, "", {}, {}, function() end)
    end, 2)
    Window("Key bindings", function() import("/lua/ui/dialogs/keybindings.lua").CreateUI() end, 1, function() moho64ui_Key(27) end)
    Window("Replays", function(over) import("/lua/ui/dialogs/replay.lua").CreateDialog(over, true, function() end) end, 1)
    Window("Saved games", function(over) import("/lua/ui/dialogs/saveload.lua").CreateLoadDialog(over, function() end, "SaveGame") end, 1)
    Window("License", function(over) import("/lua/ui/menus/eula.lua").CreateEULA(over) end, 1)
    Window("Profiles", function() import("/lua/ui/dialogs/profile.lua").CreateDialog(function() end) end, 1, function() moho64ui_Key(27) end)
    End()
end)
