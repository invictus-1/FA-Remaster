-- A replay whose map was changed since says so once (ui/app/map_sum.h). Cases by /mapcase: record, a short game; play
-- <file>, that replay from the front end. What was said is read from the log by the job (suite/replay_map.sh).
local case = (GetCommandLineArg('/mapcase', 1) or {'record'})[1]
if GetCurrentUIState() == 'frontend' then
    ForkThread(function()
        WaitSeconds(1)
        local file = (GetCommandLineArg('/mapreplay', 1) or {''})[1]
        if not LaunchReplaySession(file) then
            LOG("TEST FAIL the replay does not start: " .. file)
            LOG("TEST done: 1 failed")
            ExitApplication()
        end
    end)
else
    ForkThread(function()
        WaitSeconds(4)
        LOG("TEST ok   the game runs (" .. case .. "), beat " .. GameTick())
        LOG("TEST done: 0 failed")
        ExitApplication()
    end)
end
