-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Who gets Escape before the game's own way: the newest that asked for it.
--   TakeNextEscape(does)   the next Escape is `does`'s, once; what it returns names it for LeaveEscape, which takes it
--                          back when it was not needed (nothing happens when it was).
--   PushEscapeHandler(does) / PopEscapeHandler()   the names our windows call: a handler that stays until it, or its
--                          window, takes the newest off.
local asked = {}

function TakeNextEscape(does)
    local one = { does = does, once = true }
    table.insert(asked, one)
    return one
end

function LeaveEscape(one)
    for i = table.getn(asked), 1, -1 do
        if asked[i] == one then table.remove(asked, i) end
    end
end

function PushEscapeHandler(does)
    table.insert(asked, { does = does })
end

function PopEscapeHandler()
    if asked[1] then table.remove(asked) end
end

local gameHandleEsc = HandleEsc
function HandleEsc(yesNoOnly)
    local newest = asked[table.getn(asked)]
    if not newest then return gameHandleEsc(yesNoOnly) end
    if newest.once then LeaveEscape(newest) end
    return newest.does()
end
