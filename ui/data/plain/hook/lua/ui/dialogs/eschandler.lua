-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Windows on top of each other: the newest one's Escape goes first, then the game's own way. The one asked takes
-- itself off (PopEscapeHandler).
local waiting = {}

function PushEscapeHandler(handler)
    table.insert(waiting, handler)
end

function PopEscapeHandler()
    table.remove(waiting)
end

local gameHandleEsc = HandleEsc
function HandleEsc(yesNoOnly)
    local newest = waiting[table.getn(waiting)]
    if newest then return newest() end
    return gameHandleEsc(yesNoOnly)
end
