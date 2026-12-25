-- The replay a game writes is its own (game_session.cpp, StartReplayFile): where LastGame cannot be written the next free
-- name is taken, and "Save Replay" keeps this game's, never the one before. And a game saved in its last moment is saved.
--   moho64ui ... --stage setup --session <session> --game-lua ui/tests/replay_file.lua -- /rf_mode <restart|hold|late> /rf_flag <file>
local function arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local mode, flag = arg('/rf_mode'), arg('/rf_flag')
local function there(path)
    local f = io.open(path, 'r')
    if f then f:close() end
    return f and true or false
end
ForkThread(function()
    WaitSeconds(3)
    if mode == 'late' then
        InternalSaveGame(GetSpecialFilePath('Tester', 'late', 'SaveGame'), 'late', function() end)
        LOG("TEST note saved and gone")
        ExitApplication()
    elseif mode == 'hold' then
        LOG("TEST note the game runs")
        while not there(flag) do WaitSeconds(0.2) end
        CopyCurrentReplay('Tester', arg('/rf_name'))
        LOG("TEST note kept")
        ExitApplication()
    elseif there(flag .. '.second') then
        CopyCurrentReplay('Tester', 'kept')
        LOG("TEST note kept")
        ExitApplication()
    else
        CopyCurrentReplay('Tester', 'first')
        LOG("TEST note the first game is kept")
        while not there(flag .. '.second') do WaitSeconds(0.2) end
        RestartSession()
    end
end)
