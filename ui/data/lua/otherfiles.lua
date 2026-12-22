-- FA Remastered: a replay or a saved game made with other game files than the ones played now (Chris, 2026-12-22: with
-- FAF or without it is the player's choice, and what does not fit both is kept apart). The program refuses it
-- (ui/app/game_session.cpp, OtherFiles) and names whose it is, once, by moho64ui_OtherFiles(); the game's own dialogs
-- then say that instead of "Unable to launch replay". Used by our hooks of replay.lua and saveload.lua.
local texts = {  -- [texts]
    faf = "This was played with FAF, and you are playing without it. Choose to play with FAF, then open it again.",
    plain = "This was played without FAF, and you are playing with it. Choose to play without FAF, then open it again.",
    original = "This was recorded with the original game. FA Remastered cannot play it yet.",
}

-- The reason for the player when the last refusal was for that, once; else nil.
function Reason()
    local ask = rawget(_G, 'moho64ui_OtherFiles')
    local whose = ask and ask()
    return whose and texts[whose] and LOC(texts[whose]) or nil
end

-- A dialog's UIUtil with the reason in its message box; everything else is the game's own.
function WithReason(UIUtil)
    local ours = {}
    function ours.ShowInfoDialog(parent, text, ...)
        return UIUtil.ShowInfoDialog(parent, Reason() or text, unpack(arg))
    end
    return setmetatable(ours, { __index = UIUtil })
end
