-- The Remastered tab's Graphics Card (Chris, 2026-12-24): what it offers, what a choice sends to the program, a card that is
-- not in the PC any more. The cards are made up (MOHO64UI_CARDS); the case names what the profile has kept.
--   MOHO64UI_CARDS="1:a Card One|Card One|1|1|1;1:b Card Two|Card Two|2|1|0;1:c Old|Old|1|0|0;1:d Soft|Soft|3|1|0;1:e Card Two|Card Two|1|1|0"
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --size 1920x1080 --lua ui/tests/graphics_card.lua --frames 900
--            --log out.log -- /cardcase none|kept|gone|renamed|one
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

local KEY = 'remaster_graphics_card'
local case = (GetCommandLineArg("/cardcase", 1) or {})[1]
local O = import('/lua/options/options.lua')
local Dialog = import('/lua/ui/dialogs/options.lua')
local optionslogic = import('/lua/options/optionslogic.lua')
local Prefs = import('/lua/user/prefs.lua')
local item = optionslogic.FindOptionItem(KEY)

local function Offered()
    local out = {}
    for _, state in item.custom.states do table.insert(out, state.key .. " = " .. LOC(state.text)) end
    return table.concat(out, ", ")
end
local function Kept() return (Prefs.GetFromCurrentProfile('options') or {})[KEY] end
local function Keep(value)
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options[KEY] = value
    Prefs.SetToCurrentProfile('options', options)
end
local function Row()  -- (the dialog opened on the tab: the text the row shows, and its control)
    Dialog.CreateDialog(GetFrame(0))
    for _, b in Dialog.RemasterOptionsTabButtons(GetFrame(0)) do
        if b.tabData == O.options.remaster then b:OnClick() end
    end
    WaitSeconds(0.3)
    local combo = item.control
    return combo and combo._text and combo._text:GetText(), combo
end
local function ClickOK()
    local ok = false
    GetFrame(0):ApplyFunction(function(control)
        if not ok and control.label and control.label.GetText and control.OnClick and control.label:GetText() == LOC("<LOC _Ok>") then ok = control end
    end)
    check("the dialog's OK is found", ok ~= false, true)
    if ok then ok:OnClick() end
end

ForkThread(function()
    WaitSeconds(0.5)
    local two = "auto = Automatic, 1:a Card One = Card One, 1:b Card Two = Card Two, 1:e Card Two = Card Two (2)"
    check("the default", item.default, 'auto')
    if case == "none" then
        check("what is offered: no card that cannot be used, not the processor itself", Offered(), two)
        optionslogic.Apply(true)
        check("nothing asked for", moho64ui_Looks().card, "")
        local text, combo = Row()
        check("the row shows Automatic", text, "Automatic")
        check("four choices", combo and table.getsize(combo.keyMap), 4)
        optionslogic.SetValue(KEY, "1:b Card Two")
        ClickOK()
        WaitSeconds(0.3)
        check("after OK the profile has the card", Kept(), "1:b Card Two")
        check("and the program, for the next start", moho64ui_Looks().card, "1:b Card Two")
    elseif case == "kept" then
        Keep("1:b Card Two")
        optionslogic.Apply(true)  -- (as the program's start does)
        check("what is offered", Offered(), two)
        check("the kept card is asked for", moho64ui_Looks().card, "1:b Card Two")
        check("the row shows it", (Row()), "Card Two")
        optionslogic.SetValue(KEY, "auto")
        ClickOK()
        WaitSeconds(0.3)
        check("back to Automatic", tostring(Kept()) .. "|" .. moho64ui_Looks().card, "auto|")
    elseif case == "gone" then
        Keep("9:z My Old Card")
        optionslogic.Apply(true)
        check("the card that is gone stays a choice, said to be gone", Offered(), two .. ", 9:z My Old Card = Not found: My Old Card")
        check("the row shows it", (Row()), "Not found: My Old Card")
        ClickOK()
        WaitSeconds(0.3)
        check("and OK keeps it", Kept(), "9:z My Old Card")
        for _, odd in { 7, true } do  -- (a preferences file changed by hand)
            Keep(odd)
            check("a kept " .. type(odd) .. " does no harm", Offered(), two)
        end
    elseif case == "renamed" then
        for _, kept in { "1:b Another Name Of It", "1:b#2 Card Two", "1:b#2 Another Name Of It" } do
            Keep(kept)
            check("the renderer takes the card of the same numbers, so it is that one: " .. kept, Offered(), (string.gsub(two, "1:b Card Two =", kept .. " =")))
        end
        optionslogic.Apply(true)
        check("the row shows it by its name of today", (Row()), "Card Two")
        ClickOK()
        WaitSeconds(0.3)
        check("and OK keeps it", Kept(), "1:b#2 Another Name Of It")
    elseif case == "one" then
        local tab = O.options.remaster
        local function place(key)
            for i, one in tab.items do
                if one.key == key or one.title == key then return i end
            end
            return nil
        end
        local rows, api, water = table.getn(tab.items), place('remaster_graphics_api'), place("Water")
        check("a PC with one card", Offered(), "auto = Automatic, 1:a Card One = Card One")
        check("no choice, no row", tostring((Row())) .. " " .. tostring(place(KEY)) .. " " .. table.getn(tab.items), "nil nil " .. rows - 1)
        check("the rows below stand one higher", place("Water"), water - 1)
        local goto_, went = tab.items[1], nil
        local grid = { ScrollSetTop = function(self, axis, row) went = row end, GetParent = function() end }
        local box = { GetParent = function() return grid end }
        local group = { GetParent = function() return box end }
        for i, state in goto_.custom.states do
            if state.text == "Water" then goto_.update({ GetParent = function() return group end }, i) end
        end
        check("Go to Section still finds its header", went, water - 1)
        ClickOK()
        WaitSeconds(0.3)
        for _, kept in { "9:z My Old Card", "1:a Card One" } do  -- (a card kept: the row is there, to give it up)
            Keep(kept)
            check("with " .. kept .. " kept the row is there", (Row()), kept == "1:a Card One" and "Card One" or "Not found: My Old Card")
            check("after Graphics API, in the same number of rows as before", place(KEY) - api .. " " .. table.getn(tab.items) .. " " .. place("Water"), "1 " .. rows .. " " .. water)
            ClickOK()
            WaitSeconds(0.3)
        end
    else
        check("a case is named (-- /cardcase none|kept|gone|renamed|one)", case, "none")
    end
    local File = import('/moho64ui/lua/settingsfile.lua')
    check("the settings file does not name the card: it may go to another PC", string.find((File.Text(optionslogic.GetCurrent())), KEY, 1, true), nil)
    LOG("TEST done: " .. failed .. " failed")
end)
