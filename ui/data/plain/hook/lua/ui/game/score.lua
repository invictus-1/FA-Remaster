-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The arrow of a folded score panel goes with the rest when the interface is hidden, and comes back with it.
do
    local gameContract, gameExpand, arrow = Contract, Expand, false
    function Contract()
        gameContract()
        if controls.bg and controls.collapseArrow and not controls.collapseArrow:IsHidden() then
            controls.collapseArrow:Hide()
            arrow = true
        end
    end
    function Expand()
        gameExpand()
        if arrow and controls.collapseArrow then controls.collapseArrow:Show() end
        arrow = false
    end
end

-- Watch after Defeat (ours, gameresult.lua's hook): the player who only looks on may click an army's name to see through
-- its eyes, as in a replay; the game's list takes such a click in replays only.
function RemasterNamesClickable()
    for _, line in controls.armyLines or {} do
        if line.armyID and not line.bg then
            line:EnableHitTest()
            line.HandleEvent = function(self, event)
                if event.Type == 'ButtonPress' then
                    ConExecute('SetFocusArmy ' .. tostring(self.armyID - 1))
                    return true
                end
            end
        end
    end
end
