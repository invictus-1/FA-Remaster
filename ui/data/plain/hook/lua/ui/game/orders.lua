-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Two old faults of the original's mended. An order's button stays lit while the order waits for its place, and a second
-- click on it takes the order back: the game looks the button up by the mode's table, where it is kept by the order's name.
do
    local gameSetup = SetupOrdersControl
    function SetupOrdersControl(parent, mfd)
        local bg = gameSetup(parent, mfd)
        local CommandMode = import('/lua/ui/game/commandmode.lua')
        local function Lit(lit)
            return function(mode, data)
                local button = mode == 'order' and type(data) == 'table' and data.name and orderCheckboxMap and orderCheckboxMap[data.name]
                if button and not IsDestroyed(button) then button:SetCheck(lit) end
            end
        end
        CommandMode.AddStartBehavior(Lit(true))
        CommandMode.AddEndBehavior(Lit(false))
        return bg
    end
    -- And the tactical missiles' count has the colour for "none" only when there is none (the game asks for the nuclear ones).
    local gameCount = defaultOrdersTable.RULEUCC_Tactical.ButtonTextFunc
    defaultOrdersTable.RULEUCC_Tactical.ButtonTextFunc = function(button)
        local text = gameCount(button)
        local unit = currentSelection[1]
        if unit and not unit:IsDead() and table.getsize(currentSelection) == 1 then
            button.buttonText:SetColor(unit:GetMissileInfo().tacticalSiloStorageCount == 0 and 'ffff7f00' or 'ffffffff')
        end
        return text
    end
end
