-- FA Remastered: the Options dialog's tab buttons narrowed so that five fit (this file is a hook: the program reads it
-- after the game's /lua/ui/dialogs/options.lua, which stays as it is). Our Remastered tab (ui/data/hook/lua/options/
-- options.lua; Chris, 2026-11-08) makes a fifth; the game's dialog lays its tabs for four: each 178 wide (the button's
-- texture, /scx_menu/tab_btn/tab_btn_up.dds), the first at 10 in the panel, each next one overlapping the one before
-- by 10, so four end at 692 in the panel's 698 (/scx_menu/options/panel_bmp.dds; both widths as the game's textures
-- have them, measured by ui/tests/options_tabs.lua), and a fifth would end 162 outside. Five get 145 each.
-- Here each button, and the lit picture of the chosen one (tab_btn_selected.dds, which the dialog centres on the hidden
-- button: its SetNewPage), gets the width that fits them all, the textures drawn narrower; the places stay the dialog's
-- own (RightOf the one before). With four tabs nothing changes. The dialog and the lit picture are locals of the module,
-- which a hook does not see: they are read through the functions that use them. If a later dialog changes those, its
-- layout is left as it is.
do
    local RemasterGameCreateDialog = CreateDialog
    local RemasterGoneSaid = {}
    local function Upvalue(fn, name)
        if type(fn) ~= 'function' then return nil end
        for i = 1, 200 do
            local n, v = debug.getupvalue(fn, i)
            if not n then
                -- (the game's script has no such local any more, a FAF update: said once, so that the feature that
                -- is left out does not go in silence; the lab's hook_contract.py says the same before a push)
                if not RemasterGoneSaid[name] then
                    RemasterGoneSaid[name] = true
                    WARN("FA Remastered: /lua/ui/dialogs/options.lua has no local '" .. tostring(name) .. "' where our hook reads it: a feature of ours is left out")
                end
                return nil
            end
            if n == name then return v end
        end
    end
    -- (for the tests: the lookup itself, through the dialog's CreateDialog; ui/tests/options_tabs.lua)
    function RemasterHookLocal(name) return Upvalue(RemasterGameCreateDialog, name) end
    -- The dialog's working set while the dialog is up (what its rows show, applied or not), nil when it is not: for
    -- the settings file, which saves what the player sees and loads into it (/moho64ui/lua/settingsfile.lua).
    function RemasterWorkingSet()
        local dialog = Upvalue(RemasterGameCreateDialog, 'dialog')
        if not dialog or IsDestroyed(dialog) then return nil end
        return Upvalue(RemasterGameCreateDialog, 'currentOptionsSet')
    end

    -- A 'button' option's row cleans up after itself. The game's dialog makes such a row as a Bitmap and then gives it
    -- an OnDestroy of its own (controlTypeCreate.button: `bg.OnDestroy = function ... end`), which hides Bitmap's
    -- OnDestroy: the row's texture stays tied to the skin after the row is gone, and the next change of skin calls
    -- SetNewTexture on a destroyed control ("Game object has been destroyed"). The game's own options have no button
    -- row, so it never shows there; ours have two (Interface: Import from FAF..., Remastered: Go to Section's Show),
    -- and the score screen sets the skin first thing (score.lua CreateSkirmishScreen): after one look at those tabs in
    -- a game, End Game brought no score screen (Chris's playtest, 2026-11-09: "End game doesn't work anymore").
    -- Here the row's own OnDestroy runs, then Bitmap's. (The factory table is a local of the module, read through the
    -- functions that use it; if a later dialog changes that, a warning says so.)
    do
        local types = Upvalue(Upvalue(RemasterGameCreateDialog, 'CreateOption'), 'controlTypeCreate')
        if type(types) == 'table' and type(types.button) == 'function' then
            local gameButton = types.button
            local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
            types.button = function(parent, optionItemData)
                local bg = gameButton(parent, optionItemData)
                local rowOnDestroy = bg and rawget(bg, 'OnDestroy')
                if rowOnDestroy then
                    bg.OnDestroy = function(self)
                        rowOnDestroy(self)
                        Bitmap.OnDestroy(self)
                    end
                end
                return bg
            end
        else
            WARN("FA Remastered: the Options dialog's button rows left as the game makes them (its locals not found): a skin change after them may fail")
        end
    end

    -- the width each of n tab buttons gets: the texture's (the game's) where they fit, else what fills the panel
    function RemasterTabWidth(n)  -- (also for the tests)
        local UIUtil = import('/lua/ui/uiutil.lua')
        local panel = GetTextureDimensions(UIUtil.UIFile('/scx_menu/options/panel_bmp.dds'))
        local tab = GetTextureDimensions(UIUtil.UIFile('/scx_menu/tab_btn/tab_btn_up.dds'))
        if not (panel and tab and panel > 0 and tab > 0) or n < 1 then return nil end
        return math.min(tab, math.floor((panel - 10 + 10 * (n - 1)) / n))
    end

    -- the dialog's tab buttons in their order (each has its tab's table and is clicked to show it)
    function RemasterOptionsTabButtons(dialog)  -- (also for the tests)
        local O = import('/lua/options/options.lua')
        local byTab, out = {}, {}
        dialog:ApplyFunction(function(control)
            if control.tabData and control.OnClick and not byTab[control.tabData] then byTab[control.tabData] = control end
        end)
        for _, key in O.optionsOrder do
            local button = O.options[key] and byTab[O.options[key]]
            if button then table.insert(out, button) end
        end
        return out
    end

    -- a label wider than its room (`room` pixels) in a smaller size, never under 9: other languages' words are longer than
    -- the English ones the widths were made for (German's "Nutzeroberflaeche" on a fifth of the panel). One that fits is left.
    function RemasterFitLabel(label, room, size)  -- (also for the tests) `size`: the label's own
        if not label or IsDestroyed(label) or not label._font then return end
        while size > 9 and label.Width() > room do
            size = size - 1
            label:SetFont(label._font._family(), size)
        end
    end

    -- "Tab Defaults" (ours, Chris 2026-11-13): the options of ONE tab put back to their defaults. The game's Reset
    -- puts back every option of every tab at once (the sound's and the gameplay's with the graphics') and closes the
    -- dialog. Ours changes each row of the tab shown as a hand would (the dialog's own item.change: the control, the
    -- dialog's working set, and an option's own update, a slider's preview), so nothing is kept until OK or Apply, and
    -- Cancel leaves the options as they were. Headers and button rows have nothing to put back.
    function RemasterTabDefaults(tabData)  -- (also for the tests) -> how many rows were given their default
        local n = 0
        for _, item in (tabData and tabData.items) or {} do
            if item.type ~= 'header' and item.type ~= 'button' and item.default ~= nil and item.control and item.change then
                item.change(item.control, item.default)
                n = n + 1
            end
        end
        return n
    end
    -- its button, left of the game's Reset (found by its label: the buttons are locals of the game's CreateDialog),
    -- made as the game makes its four
    local function AddTabDefaults(dialog, currentTab)
        local UIUtil = import('/lua/ui/uiutil.lua')
        local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
        local Button = import('/lua/maui/button.lua').Button
        local reset = false
        dialog:ApplyFunction(function(control)
            if not reset and control.label and control.label.GetText and control.OnClick
                and control.label:GetText() == LOC("<LOC _Reset>") then
                reset = control
            end
        end)
        if not reset then
            WARN("FA Remastered: the Options dialog has no Reset button where our hook looks for it: Tab Defaults is left out")
            return
        end
        local btn = Button(dialog,
            UIUtil.UIFile('/scx_menu/small-short-btn/small-btn_up.dds'),
            UIUtil.UIFile('/scx_menu/small-short-btn/small-btn_down.dds'),
            UIUtil.UIFile('/scx_menu/small-short-btn/small-btn_over.dds'),
            UIUtil.UIFile('/scx_menu/small-short-btn/small-btn_dis.dds'),
            "UI_Opt_Yes_No", "UI_Opt_Affirm_Over")
        btn.label = UIUtil.CreateText(btn, "Tab Defaults", 14)
        LayoutHelpers.AtCenterIn(btn.label, btn)
        LayoutHelpers.LeftOf(btn, reset, -6)
        import('/lua/ui/game/tooltip.lua').AddButtonTooltip(btn, 'options_tab_defaults')
        btn.OnRolloverEvent = function(self, event)
            if event == 'enter' then
                self.label:SetColor('ff000000')
            elseif event == 'exit' then
                self.label:SetColor(UIUtil.fontColor)
            end
        end
        btn.OnClick = function(self, modifiers)
            local tab = currentTab()
            if tab and not IsDestroyed(tab) then RemasterTabDefaults(tab.tabData) end
        end
        dialog.remasterTabDefaults = btn  -- (for the tests)
        -- The game's four buttons fill the row (each as wide as its texture, 6 over the next, 15 from the panel's right
        -- edge): a fifth would stand out of the panel on the left. The five get the width that fits them between 15 and
        -- 15, the textures drawn narrower, as the tab buttons above; the places stay the game's own (LeftOf).
        local row = { btn }
        dialog:ApplyFunction(function(control)
            if control ~= btn and control.label and control.label.GetText and control.OnClick then
                local text = control.label:GetText()
                if text == LOC("<LOC _Reset>") or text == LOC("<LOC _Ok>") or text == LOC("<LOC _Cancel>") or text == LOC("<LOC _Apply>") then
                    table.insert(row, control)
                end
            end
        end)
        local panel = GetTextureDimensions(UIUtil.UIFile('/scx_menu/options/panel_bmp.dds'))
        local own = GetTextureDimensions(UIUtil.UIFile('/scx_menu/small-short-btn/small-btn_up.dds'))
        if table.getn(row) == 5 and panel and own and panel > 0 and own > 0 then
            local width = math.min(own, math.floor((panel - 30 + 6 * 4) / 5))
            for _, control in row do
                LayoutHelpers.SetWidth(control, width)
                RemasterFitLabel(control.label, control.Width() - LayoutHelpers.ScaleNumber(20), control == btn and 14 or 16)
            end
        else
            WARN("FA Remastered: the Options dialog's buttons left as wide as the game makes them (not its four found): Tab Defaults may stand out of the panel")
        end
    end

    -- The Remastered tab's sections show a few rows each; the others (an item's `remasterMore`, options.lua) open with the
    -- button on the section's header (Chris, 2026-12-25: "so that its easier to find things"). The dialog makes every row,
    -- so that a preset level, which changes only options with a control, and Tab Defaults reach them all; here the grid is
    -- laid again with the open ones. A row left out hangs unseen in the grid's own tree: gone with the dialog, and ended by
    -- hand before the page changes (the dialog ends the grid's rows alone). `remasterWith`: a row never shown.
    local RemasterOpen = {}  -- (section title -> true; kept while this interface lives)
    local RemasterPage = false  -- the page shown, when it has sections that open: { grid, rows = { { control, item, section } } }

    local function PageThere() return RemasterPage and not IsDestroyed(RemasterPage.grid) and RemasterPage or false end
    -- the page's rows laid: the line of the grid each has (nil: left out)
    local function LayPage(top)
        local page = PageThere()
        local grid, lines = page.grid, {}
        for _, row in page.rows do
            row.line = nil
            if row.item.type == 'header' or not row.item.remasterWith and (not row.item.remasterMore or RemasterOpen[row.section]) then
                table.insert(lines, row)
                row.line = table.getn(lines)
            end
        end
        grid:DeleteAll(true)  -- (hides them, ends none)
        grid:AppendCols(1, true)
        grid:AppendRows(table.getn(lines), true)
        for line, row in lines do grid:SetItem(row.control, 1, line, true) end
        grid:EndBatch()
        grid:ScrollSetTop('Vert', top)
        for _, row in page.rows do
            if row.button then
                row.button.label:SetText(RemasterOpen[row.section] and LOC("Fewer") or string.format(LOC("%d more"), row.more))
                RemasterFitLabel(row.button.label, row.button.Width() - import('/lua/maui/layouthelpers.lua').ScaleNumber(6), 12)
            end
        end
    end
    -- the titles of rows that do nothing while another option is off (options.lua, RemasterNeeds) in grey, as the choices stand
    local function GreyPage(anew)
        local page, set = PageThere(), Upvalue(RemasterGameCreateDialog, 'currentOptionsSet')
        if not page or not set then return end
        local needs = import('/lua/options/options.lua').RemasterNeeds
        for _, row in page.rows do
            local other = needs[row.item.key]
            local label = other and row.control._label
            if label and not IsDestroyed(label) then
                local off = set[other] == 0
                if anew or off ~= (row.grey or false) then
                    row.grey = off
                    label:SetColor(off and 'ff7c8a8a' or import('/lua/ui/uiutil.lua').fontColor)
                end
            end
        end
    end
    function RemasterGreyTitles() GreyPage(true) end  -- (after another painted a title: the command palette's light on the row found)
    -- a section opened or closed; its rows brought into view, the header at the least
    local function OpenSection(title, on)
        local page = PageThere()
        local _, _, seen, seenEnd = page.grid:GetScrollValues('Vert')
        RemasterOpen[title] = on or nil
        LayPage(seen + 1)
        local first, last
        for _, row in page.rows do
            if row.section == title and row.line then first, last = first or row.line, row.line end
        end
        if on and first and last > seenEnd then page.grid:ScrollSetTop('Vert', math.min(first, last - (seenEnd - seen) + 1)) end
    end
    -- after the dialog made a page's rows
    local function BeginPage(gameSetNewPage, tabData)
        RemasterPage = false
        local more, section = {}, false
        for _, item in (tabData and tabData.items) or {} do
            if item.type == 'header' then section = item.title end
            if item.remasterMore and not item.remasterWith then more[section] = (more[section] or 0) + 1 end
        end
        if not next(more) then return end
        local grid = Upvalue(gameSetNewPage, 'optionGrid')
        local _, lines = 0, 0
        if grid then _, lines = grid:GetDimensions() end
        if lines ~= table.getn(tabData.items) then
            WARN("FA Remastered: the Options dialog's rows are not as our hook knows them: every section of the Remastered tab stays open")
            return
        end
        local UIUtil = import('/lua/ui/uiutil.lua')
        local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
        local page = { grid = grid, rows = {} }
        for i, item in tabData.items do
            if item.type == 'header' then section = item.title elseif i == 1 then section = false end
            local row = { control = grid:GetItem(1, i), item = item, section = section }
            if item.type == 'header' and more[section] then
                local title = section
                row.more = more[section]
                row.button = UIUtil.CreateButtonStd(row.control, '/dialogs/standard-small_btn/standard-small', "", 12, 2, 0, "UI_Opt_Mini_Button_Click", "UI_Opt_Mini_Button_Over")
                LayoutHelpers.AtRightIn(row.button, row.control, 10)
                LayoutHelpers.AtVerticalCenterIn(row.button, row.control)
                -- (over the header's empty group for a control, which lies there at a child's own depth and would take the click)
                row.button.Depth:Set(function() return row.control.Depth() + 10 end)
                row.button.OnClick = function(self, modifiers) OpenSection(title, not RemasterOpen[title]) end
            end
            table.insert(page.rows, row)
        end
        RemasterPage = page
        LayPage(1)
        -- (heard at each choice, a preset's too: what a drop-down's own OnClick does, then the greys)
        for _, row in page.rows do
            local combo = row.item.type == 'toggle' and row.item.control
            local own = combo and combo.OnClick
            if own then
                combo.OnClick = function(self, index, text, skipUpdate)
                    own(self, index, text, skipUpdate)
                    GreyPage()
                end
            end
        end
        GreyPage()
    end
    local function EndPage()
        local page = PageThere()
        RemasterPage = false
        for _, row in (page and page.rows) or {} do
            if not row.line and not IsDestroyed(row.control) then row.control:Destroy() end
        end
    end
    -- "Go to Section" (options.lua): that section opened, its header at the top; no title: all of them. False: not this grid
    function RemasterGoToSection(grid, title)
        local page = PageThere()
        if not page or page.grid ~= grid then return false end
        for _, row in page.rows do
            if row.more and (not title or row.section == title) then RemasterOpen[row.section] = true end
        end
        LayPage(1)
        for _, row in page.rows do
            if title and row.item.type == 'header' and row.section == title then grid:ScrollSetTop('Vert', row.line) end
        end
        return true
    end
    -- an option's row brought into view, its section opened (the command palette; also for the tests): whether it was here
    function RemasterShowRow(key)
        local page = PageThere()
        for _, row in (page and page.rows) or {} do
            if row.item.key == key and not row.item.remasterWith then
                if not row.line then OpenSection(row.section, true) end
                page.grid:ScrollSetTop('Vert', row.line - 2)
                return true
            end
        end
        return false
    end
    function RemasterCloseSections()  -- (for the tests: as a new interface has them)
        RemasterOpen = {}
        if PageThere() then LayPage(1) end
    end

    -- Cancel takes back what was tried on every tab. An option that is heard while it is dragged (the volumes) keeps what
    -- was before in its `init` and gives it back in its `cancel`; the game's dialog calls the first each time the tab is
    -- opened, so a second look at Sound took the tried volume for the old one, and the second for the tab shown only.
    local RemasterGiveInits = false
    local function RemasterHoldInits()
        if RemasterGiveInits then RemasterGiveInits() end
        local held = {}
        for _, tab in import('/lua/options/options.lua').options do
            for _, item in tab.items or {} do
                if type(item.init) == 'function' and type(item.cancel) == 'function' then
                    local one = {item = item, init = item.init, known = false}
                    item.init = function()
                        if one.known then return end
                        one.known = true
                        one.init()
                    end
                    table.insert(held, one)
                end
            end
        end
        RemasterGiveInits = function()
            for _, one in held do one.item.init = one.init end
            RemasterGiveInits = false
        end
        return held
    end

    -- After Apply the values now in force are the old ones Cancel goes back to: each item's own `init` notes them again.
    -- (The Apply button is a local of the game's dialog; what it calls is not.)
    do
        local logic = import('/lua/options/optionslogic.lua')
        if rawget(logic, 'RemasterAfterSet') == nil then  -- (once, however often this file is read)
            local gameSet = logic.SetCurrent
            rawset(logic, 'RemasterAfterSet', false)
            logic.SetCurrent = function(...)
                local result = gameSet(unpack(arg))
                local after = rawget(logic, 'RemasterAfterSet')
                if after then after() end
                return result
            end
        end
    end

    function CreateDialog(over, exitBehavior)
        -- (the sliders that showed their effect while dragged are given the kept values when the dialog closes, by
        -- OK or by Cancel: options.lua's RemasterEndPreview, before the caller's own exit)
        local sorted, whyNot = pcall(import('/lua/options/options.lua').RemasterCardRow)
        if not sorted then WARN("FA Remastered: the Options' Graphics Card row: " .. tostring(whyNot)) end
        local held = RemasterHoldInits()
        local logic = import('/lua/options/optionslogic.lua')
        rawset(logic, 'RemasterAfterSet', function()
            for _, one in held do
                if one.known then one.init() end
            end
        end)
        RemasterGameCreateDialog(over, function()
            rawset(logic, 'RemasterAfterSet', false)
            if RemasterGiveInits then RemasterGiveInits() end
            local ended, why = pcall(import('/lua/options/options.lua').RemasterEndPreview)
            if not ended then WARN("FA Remastered: the Options' slider preview was not ended: " .. tostring(why)) end
            if exitBehavior then exitBehavior() end
        end)
        local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
        local dialog = Upvalue(RemasterGameCreateDialog, 'dialog')
        local gameSetNewPage = SetNewPage  -- (the dialog's own, made anew by each CreateDialog)
        if dialog and dialog.cancelBtn and dialog.cancelBtn.OnClick then
            local gameCancel = dialog.cancelBtn.OnClick
            dialog.cancelBtn.OnClick = function(self, modifiers)
                for _, one in held do
                    if one.known then one.item.cancel() end
                end
                return gameCancel(self, modifiers)
            end
        end
        if not dialog or IsDestroyed(dialog) or type(gameSetNewPage) ~= 'function'
            or Upvalue(gameSetNewPage, 'currentTabBitmap') == nil then
            WARN("FA Remastered: the Options dialog's tabs left as the game lays them (its locals not found)")
            return
        end
        AddTabDefaults(dialog, function() return Upvalue(gameSetNewPage, 'currentTabButton') end)
        local buttons = RemasterOptionsTabButtons(dialog)
        local width = RemasterTabWidth(table.getn(buttons))
        if not width then return end
        for _, button in buttons do
            LayoutHelpers.SetWidth(button, width)
            RemasterFitLabel(button.label, button.Width() - LayoutHelpers.ScaleNumber(12), 16)
        end
        -- the chosen tab's lit picture as wide as its button: the first tab's, made already, and each later one's; its
        -- label and the page's titles (made with it, 9 into a cell of 329) fitted as the buttons'
        local function FitLit()
            local lit, button = Upvalue(gameSetNewPage, 'currentTabBitmap'), Upvalue(gameSetNewPage, 'currentTabButton')
            if lit and button and not IsDestroyed(lit) and not IsDestroyed(button) then
                lit.Width:Set(function() return button.Width() end)
                dialog.remasterLitTab = lit  -- (for the tests)
                lit:ApplyFunction(function(control)
                    if control.GetText then RemasterFitLabel(control, button.Width() - LayoutHelpers.ScaleNumber(12), 16) end
                end)
            end
            dialog:ApplyFunction(function(control)
                if control._label then RemasterFitLabel(control._label, LayoutHelpers.ScaleNumber(316), 16) end
                if control._button and control._button.label then  -- (a row's small button, "Import from FAF...")
                    RemasterFitLabel(control._button.label, control._button.Width() - LayoutHelpers.ScaleNumber(6), 12)
                end
            end)
        end
        FitLit()
        BeginPage(gameSetNewPage, (Upvalue(gameSetNewPage, 'currentTabButton') or {}).tabData)
        SetNewPage = function(tabControl)
            EndPage()
            gameSetNewPage(tabControl)
            FitLit()
            BeginPage(gameSetNewPage, tabControl.tabData)
        end
        -- The graphics-memory strip under the dialog, on its Video and Remastered tabs (ours; Chris's wish of 2026-11-14,
        -- /moho64ui/lua/memory_strip.lua): it reads the tab shown and the dialog's working set, both locals of the
        -- game's module, through the functions that use them.
        local attached, why = pcall(function()
            return import('/moho64ui/lua/memory_strip.lua').Attach(dialog,
                function() return Upvalue(gameSetNewPage, 'currentTabButton') end,
                function() return Upvalue(RemasterGameCreateDialog, 'currentOptionsSet') end)
        end)
        if not attached then WARN("FA Remastered: the Options' graphics-memory strip: " .. tostring(why)) end
    end
end
