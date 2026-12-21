-- Our own texts in another language, as the screens show them (GitHub issue 26): every word that comes through LOC is
-- marked with a ~ before it, the game's own texts too; then the screens of ours are opened and each word shown without a
-- mark is one that no translation can reach. Known names (keys, products, numbers' units) are let by.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/translation_shown.lua --frames 1200
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end

local asking = false
local function Marked(text)
    if string.find(text, "~", 1, true) or string.find(text, "{", 1, true) then return text end
    local out = string.gsub(" " .. text, "([^%%%a%d%.])(%a[%a']+)", "%1~%2")
    return string.sub(out, 2)
end
local marks = setmetatable({}, { __index = function(_, text)
    if asking or type(text) ~= 'string' then return nil end
    asking = true
    local ok, own = pcall(LOC, text)
    asking = false
    return ok and type(own) == 'string' and Marked(own) or nil
end })

-- names that are the same in every language
local kNames = {}
for _, name in { "FA", "Remastered", "Direct3D", "Vulkan", "Windows", "FAF", "FSR", "FXAA", "MSAA", "SMAA", "Desktop", "Ctrl", "Shift", "Alt", "fps", "ms", "GB", "MB",
                 "Enter", "Esc", "Escape", "Tab", "Hz" } do kNames[name] = true end

local function Bare(line)  -- the words of a shown line without a mark
    local bare = {}
    for before, word in string.gfind(" " .. line, "([^%a%d%.'])(%a[%a']+)") do
        if before ~= "~" and not kNames[word] then table.insert(bare, word) end
    end
    return bare
end

local seen, lines = {}, 0
local function Look(where)
    local found = {}
    local function Take(text)
        if type(text) ~= 'string' or text == "" then return end
        if not seen[where .. text] then
            seen[where .. text] = true
            lines = lines + 1
            if table.getn(Bare(text)) > 0 then table.insert(found, text) end
        end
    end
    for head = 0, GetNumRootFrames() - 1 do
        GetFrame(head):ApplyFunction(function(control)
            if control:IsHidden() then return end
            if control.GetText and control.SetText then
                Take(control:GetText())
            elseif control.GetItemCount and control.GetItem then
                for i = 0, control:GetItemCount() - 1 do Take(control:GetItem(i)) end
            end
        end)
    end
    return found
end
local function Expect(where)
    local found = Look(where)
    for _, text in found do LOG("TEST note " .. where .. ": not translatable: " .. text) end
    check(where .. ": every word can be translated", table.getn(found), 0)
end

ForkThread(function()
    WaitSeconds(1)
    RemasterTextsForTests(marks)
    check("a text of ours is marked", LOC("Frame Rate"), "~Frame ~Rate")
    check("one of the game's too", LOC("<LOC _Cancel>Cancel"), "~Cancel")
    -- the main menu made anew, now with the marks; what it still shows without one is looked at once
    import("/lua/ui/menus/main.lua").CreateUI()
    WaitSeconds(3)
    -- (the game's own buttons, its profile and its rights line: made or worded by the game before the marks)
    for _, text in { "Tester", "Change Profile", "Campaign", "Skirmish", "Multiplayer LAN", "Replay", "Mods Manager", "Extras", "Options", "Exit" } do
        seen["menu" .. text] = true
    end
    local open = {}
    for _, text in Look("menu") do
        if not string.find(text, "Gas Powered Games", 1, true) then table.insert(open, text) end
    end
    for _, text in open do LOG("TEST note menu: not translatable: " .. text) end
    check("menu: every word of ours can be translated", table.getn(open), 0)
    local menu = seen
    local function Fresh(where)  -- (what the menu behind shows is not judged again)
        local known = {}
        for key in menu do
            if string.sub(key, 1, 4) == "menu" then table.insert(known, string.sub(key, 5)) end
        end
        for _, text in known do seen[where .. text] = true end
    end

    -- the options, tab by tab, from top to bottom
    local Dialog = import('/lua/ui/dialogs/options.lua')
    Dialog.CreateDialog(GetFrame(0))
    local count = table.getn(Dialog.RemasterOptionsTabButtons(GetFrame(0)))
    for i = 1, count do
        local button = Dialog.RemasterOptionsTabButtons(GetFrame(0))[i]
        local where = "options, " .. tostring(button.tabData.key)
        Fresh(where)
        button:OnClick({})
        WaitSeconds(0.2)
        local grid = false
        GetFrame(0):ApplyFunction(function(control)
            if not grid and control._label and control._label._tipText then grid = control:GetParent() end
        end)
        local all = {}
        for step = 1, 40 do
            for _, text in Look(where) do table.insert(all, text) end
            if not grid then break end
            local _, max, _, bottom = grid:GetScrollValues('Vert')
            if bottom >= max then break end
            grid:ScrollPages('Vert', 1)
            WaitFrames(2)
        end
        for _, text in all do LOG("TEST note " .. where .. ": not translatable: " .. text) end
        check(where .. ": every word can be translated", table.getn(all), 0)
    end
    -- the tips of every option of ours
    local tips, items = 0, 0
    for _, tab in import('/lua/options/optionslogic.lua').GetOptionsData() do
        for _, item in tab.items do
            if item.key and string.find(item.key, "^remaster") then
                items = items + 1
                for _, text in { item.title or "", item.tip or "" } do
                    if table.getn(Bare(LOC(text))) > 0 then
                        tips = tips + 1
                        LOG("TEST note the tip of " .. item.key .. ": " .. string.sub(LOC(text), 1, 120))
                    end
                end
            end
        end
    end
    check("the tips of our " .. items .. " options", tips, 0)

    -- our boxes, one after another
    local function Box(where, open, close)
        open()
        WaitSeconds(0.3)
        Fresh(where)
        Expect(where)
        close()
        WaitSeconds(0.1)
    end
    local Palette = import("/moho64ui/lua/palette.lua")
    Box("palette", Palette.Open, Palette.Close)
    local Settings = import("/moho64ui/lua/settingsfile.lua")
    Box("settings file", Settings.Choose, function() Settings.Controls.box:Close() end)
    local Reports = import("/moho64ui/lua/reportopen.lua")
    Box("open a report", function() Reports.Choose() end, function() Reports.Controls.box:Close() end)
    local Advice = import("/moho64ui/lua/firstadvice.lua")
    Box("first advice", function()
        Advice.Show({ remaster_preset = 1 }, Advice.Lines({ remaster_preset = 1 }, { remaster_preset = 4 }, 6144, false, 25), true)
    end, function() Advice.Controls.box:Close() end)
    LOG("TEST note " .. lines .. " different lines looked at")
    LOG("TEST done: " .. failed .. " failed")
end)
