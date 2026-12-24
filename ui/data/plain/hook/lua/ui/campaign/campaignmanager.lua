-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The original opens the next operation's briefing in the menu after a lost operation too, though that one is still
-- locked. As with FAF (ui/data/hook, the same file): only after a won one.
local GameOperationVictory = OperationVictory
function OperationVictory(ending, skipDialog)
    -- (a won operation played again and lost stays won: the game noted the loss, which locked the next one again)
    local Prefs = import('/lua/user/prefs.lua')
    local function Noted()
        local all = Prefs.GetFromCurrentProfile('campaign') or {}
        local operations = ending.campaignID and all[ending.campaignID]
        local operation = operations and ending.opKey and operations[ending.opKey]
        return operation and ending.difficulty and operation[ending.difficulty], all
    end
    local was = Noted()
    local primary, secondary = was and was.allPrimary == true, was and was.allSecondary == true
    GameOperationVictory(ending, skipDialog)
    local now, all = Noted()
    if now and (primary or secondary) then
        now.allPrimary = now.allPrimary or primary
        now.allSecondary = now.allSecondary or secondary
        Prefs.SetToCurrentProfile('campaign', all)
        SavePreferences()
    end
    if not skipDialog and not ending.success then SetFrontEndData('NextOpBriefing', false) end
end
