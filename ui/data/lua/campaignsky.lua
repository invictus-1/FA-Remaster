-- FA Remastered: day, night and weather in the campaign (Chris, 2026-12-07: "pretty much like how we have it for
-- skirmish"). The choices stand on the operation's briefing (hook/lua/ui/campaign/operationbriefing.lua), are kept in the
-- profile for the next operation, and go into every campaign launch as the skirmish lobby's own options
-- (hook/lua/SinglePlayerLaunch.lua), so a restart, a record and a saved game keep them. Only seen: nothing in the
-- simulation depends on them.
local Prefs = import('/lua/user/prefs.lua')
local prefKey = 'RemasterCampaignSky'
local keys = {'RemasterDayStart', 'RemasterDayLength', 'RemasterWeather'}

-- The lobby's lists, in the lobby's words. "Map's Own Light" is left out: the panel's switch does that.
local function Lists()
    local lists = {}
    for _, option in import('/lua/ui/lobby/lobbyOptions.lua').globalOpts do
        if table.find(keys, option.key) then
            local list = {key = option.key, label = option.label, help = option.help, texts = {}, values = {}}
            for i, value in option.values do
                local key = type(value) == 'table' and value.key or value
                if key ~= 'map' then
                    table.insert(list.values, key)
                    table.insert(list.texts, type(value) == 'table' and value.text or string.format(option.value_text, value))
                    if i == option.default then list.default = key end
                end
            end
            lists[option.key] = list
        end
    end
    return lists
end

-- What is chosen: {on = true, RemasterDayStart = 'morning', ...}; a key the lists no longer have gives the default.
function Chosen()
    local kept = Prefs.GetFromCurrentProfile(prefKey) or {}
    local chosen = {on = kept.on ~= false}
    for key, list in Lists() do
        chosen[key] = table.find(list.values, kept[key]) and kept[key] or list.default
    end
    return chosen
end

function Choose(key, value)
    local chosen = Chosen()
    chosen[key] = value
    Prefs.SetToCurrentProfile(prefKey, chosen)
end

-- The choices as game options, into a campaign session's Options.
function AddTo(options)
    local chosen = Chosen()
    for _, key in keys do
        options[key] = chosen[key]
    end
    if not chosen.on then options.RemasterDayStart = 'map' end
end

-- The panel at the briefing's top right corner.
function CreatePanel(parent)
    local UIUtil = import('/lua/ui/uiutil.lua')
    local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
    local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
    local Combo = import('/lua/ui/controls/combo.lua').Combo
    local Tooltip = import('/lua/ui/game/tooltip.lua')
    local chosen, lists = Chosen(), Lists()

    local panel = Bitmap(parent)
    panel:SetSolidColor('d8060c10')
    LayoutHelpers.SetDimensions(panel, 336, 138)
    LayoutHelpers.AtRightTopIn(panel, parent, 16, 64)
    LayoutHelpers.DepthOverParent(panel, parent, 20)
    panel.combos = {}
    -- (a frame as thin as the briefing's own bar has, and its colour)
    local function Frame(control, colour)
        for _, side in {'Top', 'Bottom', 'Left', 'Right'} do
            local line = Bitmap(control)
            line:SetSolidColor(colour)
            line:DisableHitTest()
            LayoutHelpers.FillParent(line, control)
            if side == 'Top' then line.Bottom:Set(function() return control.Top() + 1 end)
            elseif side == 'Bottom' then line.Top:Set(function() return control.Bottom() - 1 end)
            elseif side == 'Left' then line.Right:Set(function() return control.Left() + 1 end)
            else line.Left:Set(function() return control.Right() - 1 end) end
        end
    end
    Frame(panel, 'aabadbdb')

    if DiskGetFileInfo('/lua/version.lua') then
        panel.switch = UIUtil.CreateCheckbox(panel, '/CHECKBOX/', LOC('Day, Night and Weather'), true, 14)
    else  -- (without FAF: the original's own box, a text beside it)
        panel.switch = UIUtil.CreateCheckboxStd(panel, '/dialogs/check-box_btn/radio')
        local text = UIUtil.CreateText(panel.switch, LOC('Day, Night and Weather'), 14, UIUtil.bodyFont)
        LayoutHelpers.RightOf(text, panel.switch, 2)
        LayoutHelpers.AtVerticalCenterIn(text, panel.switch)
        text.HandleEvent = function(self, event) return panel.switch:HandleEvent(event) end
    end
    LayoutHelpers.AtLeftTopIn(panel.switch, panel, 10, 8)
    Tooltip.AddControlTooltipManual(panel.switch, 'Day, Night and Weather',
        'On: the sun, the night and the weather of FA Remastered. Off: the map\'s fixed light, as in the original game.', 0.5, 260)

    for i, name in keys do
        local key, list = name, lists[name]  -- (locals: this Lua's loop variable is one for all rounds)
        local label = UIUtil.CreateText(panel, list.label, 14, UIUtil.bodyFont)
        LayoutHelpers.AtLeftTopIn(label, panel, 12, 12 + 30 * i)
        local field = Bitmap(panel)
        field:SetSolidColor('ff0c1a20')
        field:DisableHitTest()
        Frame(field, '66badbdb')
        local combo = Combo(panel, 14, 12, nil, nil, 'UI_Tab_Rollover_01', 'UI_Tab_Click_01')
        LayoutHelpers.SetWidth(combo, 180)
        LayoutHelpers.AtLeftTopIn(combo, panel, 142, 12 + 30 * i)
        LayoutHelpers.DepthOverParent(combo, field, 5)
        field.Left:Set(function() return combo.Left() - LayoutHelpers.ScaleNumber(4) end)
        field.Right:Set(function() return combo.Right() + LayoutHelpers.ScaleNumber(2) end)
        field.Top:Set(function() return combo.Top() - LayoutHelpers.ScaleNumber(3) end)
        field.Bottom:Set(function() return combo.Bottom() + LayoutHelpers.ScaleNumber(3) end)
        combo:AddItems(list.texts, table.find(list.values, chosen[key]))
        combo.OnClick = function(self, index)
            Choose(key, list.values[index])
        end
        Tooltip.AddControlTooltipManual(label, list.label, list.help, 0.5, 260)
        panel.combos[key] = combo
    end

    local function Show(on)
        for _, combo in panel.combos do
            if on then combo:Enable() else combo:Disable() end
            combo:SetAlpha(on and 1 or 0.4, true)
        end
    end
    panel.switch:SetCheck(chosen.on, true)
    Show(chosen.on)
    panel.switch.OnCheck = function(self, checked)
        Choose('on', checked)
        Show(checked)
    end
    return panel
end
