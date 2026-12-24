-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- (the plain game has no recall vote: a saved game has nothing of it to keep)
function GetCannotRequestRecallReason()
    return nil
end

function SetCannotRequestRecallReason()
end

-- Two others make or break an alliance (seen by an observer and in a replay): the game's own handler asks for a name that
-- is not there and ends in a script error, and the rest of that beat's news with it.
function AnnouncementHandler(announcements)
    local texts = {
        accept = '<LOC diplomacy_0009>%s and %s are now allies.',
        ['break'] = '<LOC diplomacy_0010>%s and %s are no longer allies.',
    }
    local armies = GetArmiesTable().armiesTable
    for _, one in announcements do
        local from, to = armies[one.From], armies[one.To]
        if texts[one.Action] and from and to then Announce(LOCF(texts[one.Action], from.nickname, to.nickname)) end
    end
end
