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
    panel:SetSolidColor('b0101820')
    LayoutHelpers.SetDimensions(panel, 330, 134)
    LayoutHelpers.AtRightTopIn(panel, parent, 16, 64)
    LayoutHelpers.DepthOverParent(panel, parent, 20)
    panel.combos = {}

    panel.switch = UIUtil.CreateCheckbox(panel, '/CHECKBOX/', 'Day, Night and Weather', true, 14)
    LayoutHelpers.AtLeftTopIn(panel.switch, panel, 10, 8)
    Tooltip.AddControlTooltipManual(panel.switch, 'Day, Night and Weather',
        'On: the sun, the night and the weather of FA Remastered. Off: the map\'s fixed light, as in the original game.', 0.5, 260)

    for i, key in keys do
        local list = lists[key]
        local label = UIUtil.CreateText(panel, list.label, 14, UIUtil.bodyFont)
        LayoutHelpers.AtLeftTopIn(label, panel, 12, 14 + 30 * i)
        local combo = Combo(panel, 14, 12, nil, nil, 'UI_Tab_Rollover_01', 'UI_Tab_Click_01')
        LayoutHelpers.SetWidth(combo, 180)
        LayoutHelpers.AtLeftTopIn(combo, panel, 138, 11 + 30 * i)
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
