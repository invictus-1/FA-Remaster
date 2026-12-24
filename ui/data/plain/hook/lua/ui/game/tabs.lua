-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
function FocusArmyChanged()  -- (nothing of the plain menu hangs on the army looked at)
end

-- (announcement.lua's hook: which announcements go first, and which stand for the newest state only)
do
    local function As(kind, call)
        local Announcement = import('/lua/ui/game/announcement.lua')
        Announcement.RemasterNext = kind
        local ok, why = pcall(call)
        Announcement.RemasterNext = false
        if not ok then error(why, 0) end
    end
    local gamePause, gameAnnounce = OnPause, TabAnnouncement
    function OnPause(state, pausedBy, timeoutsRemaining, isOwner)
        As('pause', function() gamePause(state, pausedBy, timeoutsRemaining, isOwner) end)
    end
    function TabAnnouncement(tabID, text)
        As(tabID == 'main' and 'own', function() gameAnnounce(tabID, text) end)
    end
end

-- "Are you sure you'd like to quit?" of a replay: Escape is its No (the game names a third button, which it has not).
actions.EndMPGame = function()
    UIUtil.QuickDialog(GetFrame(0), "<LOC EXITDLG_0001>Are you sure you'd like to quit?",
        "<LOC _Yes>", EndGame,
        "<LOC _No>", nil,
        nil, nil,
        true,
        {escapeButton = 2, enterButton = 1, worldCover = true})
end
