-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Three old faults of the original's mended.
-- A template's key in build mode: the game never says that the key was taken, so its error sounds and the mode closes.
function HandleBuildModeKey(key)
    if capturingKeys then return ProcessKeybinding(key) end
    return BuildTemplate(key)
end

-- The repeat key in build mode: the game asks for a button that is never made; it is the panel's first, while that one
-- repeats (on the selection's tab it saves a template).
function ToggleInfinateMode()
    local button = controls.extraBtn1
    if button and controls.constructionTab:IsChecked() and not button:IsDisabled() then button:ToggleCheck() end
end

-- The selection's list: with as many kinds low on fuel as not, the game leaves those that are not out.
do
    local gameFormat = FormatData
    function FormatData(units, kind)
        local shown = gameFormat(units, kind)
        if kind ~= 'selection' then return shown end
        for _, entry in shown do
            if entry.type == 'unitstack' and not entry.lowFuel then return shown end
        end
        local stacks, order = {}, {}
        for _, unit in units do
            local fuel = unit:GetFuelRatio()
            if not (unit:IsInCategory('AIR') and fuel < .2 and fuel > -1) then
                local id = unit:GetBlueprint().BlueprintId
                if not stacks[id] then
                    stacks[id] = {}
                    table.insert(order, id)
                end
                table.insert(stacks[id], unit)
            end
        end
        for i, id in order do table.insert(shown, i, {type = 'unitstack', id = id, units = stacks[id]}) end
        return shown
    end
end
