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
