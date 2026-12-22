-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The original opens the next operation's briefing in the menu after a lost operation too, though that one is still
-- locked. As with FAF (ui/data/hook, the same file): only after a won one.
local GameOperationVictory = OperationVictory
function OperationVictory(ending, skipDialog)
    GameOperationVictory(ending, skipDialog)
    if not skipDialog and not ending.success then SetFrontEndData('NextOpBriefing', false) end
end
