-- A game left while a photo of it is being made (ui/app/game_session.cpp, GameSession::End): the photo is given up, and the next game's
-- photo is whole. Needs a window (its picture lives on from game to game; without one each game has its own):
--   --stage frontend --window --size 1600x900 --lua ui/tests/photo_leave.lua --lua-again --game-lua ui/tests/photo_leave.lua --frames 6000
-- The host logs "a photo was still being made as the game ended: given up" after the first game.
local MAP = '/maps/SCMP_009/SCMP_009_scenario.lua'
local function say(ok, what) LOG((ok and "TEST ok   " or "TEST FAIL ") .. what) return ok and 0 or 1 end
local function until_(cond, seconds)
    local from = CurrentTime()
    while not cond() and CurrentTime() - from < seconds do WaitFrames(1) end
    return cond() and true or false
end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(1)
        local n = (GetFrontEndData('photo_leave_games') or 0) + 1
        SetFrontEndData('photo_leave_games', n)
        if n <= 2 then import('/lua/SinglePlayerLaunch.lua').StartCommandLineSession(MAP, false) end
    end)
    return
end
ForkThread(function()
    local n, bad = GetFrontEndData('photo_leave_games') or 0, 0
    WaitSeconds(6)
    bad = bad + say(GetGameTimeSeconds() > 1, "game " .. n .. " runs")
    bad = bad + say(not moho64ui_PhotoMode().taking, "game " .. n .. ": no photo is being made yet")
    ConExecute(n == 1 and "remaster_photo fine" or "remaster_photo")
    WaitFrames(2)
    bad = bad + say(moho64ui_PhotoMode().taking, "game " .. n .. ": a photo is being made")
    if n == 1 then
        if bad > 0 then LOG("TEST done: " .. bad .. " failed") end
        ExitGame()
        return
    end
    bad = bad + say(until_(function() return not moho64ui_PhotoMode().taking end, 60), "game 2: its photo is done")
    LOG("TEST done: " .. bad .. " failed")
    ExitApplication()
end)
