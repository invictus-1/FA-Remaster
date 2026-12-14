-- What the long-frame log keeps of a Lua collection lies outside the game's own block of memory (src/core/sim_heap.h),
-- which goes with the game: two games in one run of the program, in each a whole collection of the simulation's state
-- on the window's thread inside the block, as a paused beat or a beat run on that thread does one (GitHub issue 18: a
-- crash in the second game). Needs the log on (it is in a live window; here MOHO64UI_LONG_FRAMES=1) and saved
-- games on (the default: without them the game does not lie in the block).
--   MOHO64UI_LONG_FRAMES=1 moho64ui --own ui/data --init <init.lua> --prefs <a COPY> --stage setup --size 1920x1080
--      --quiet --session <a session> --game-lua ui/tests/long_frames_block.lua --frames 1500 --log out.log
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local key = "moho64ui_test_longframesblock"  -- (how many checks failed in the first game; not set: this is the first)
local function collections(game)
    for i = 1, 3 do
        local text, outside, inBlock = moho64ui_LongFrameCollectionForTests()
        local which = game .. ", collection " .. i .. ": "
        check(which .. "the game lies in the block", inBlock, true)
        check(which .. "it is noted, with the heap left after it",
            text and string.find(text, "^%(a Lua collection: the simulation's state, %d+ MB left%)$") ~= nil, true)
        check(which .. "what the log keeps lies outside the block", outside, true)
        WaitSeconds(0.5)
    end
end
ForkThread(function()
    WaitSeconds(6)
    local before = GetPreference(key, false)
    if not before then
        collections("the first game")
        SetPreference(key, failed + 1)
        SavePreferences()
        RestartSession()
        return
    end
    SetPreference(key, false)
    SavePreferences()
    check("no check failed in the first", before - 1, 0)
    collections("the second game")
    LOG("TEST done: " .. failed .. " failed")
end)
