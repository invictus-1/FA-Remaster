-- The player's files: saved games and replays are kept, loaded and removed in the player's own folders only. The ordinary
-- names work (a saved game, a campaign's, a replay kept, looked up and removed); any other path or name does nothing.
--   moho64ui ... --stage setup --session <session_ai.lua> --seed 7 --no-world --game-lua ui/tests/own_files.lua
--            --frames 20000 --log out.log
-- The caller then looks through the folder: no file named "elsewhere", and "bait.SCFAReplay" still beside savegames/.
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end

ForkThread(function()
    WaitSeconds(3)
    local me = import("/lua/user/prefs.lua").GetCurrentProfile().Name
    local saves, replays = GetSpecialFolder('SaveGame'), GetSpecialFolder('Replay')
    local said
    local function Save(path)
        said = nil
        InternalSaveGame(path, "Own Files", function(worked, why) said = tostring(worked) .. (worked and "" or " " .. tostring(why)) end)
        local frames = 0
        while not said and frames < 600 do WaitFrames(1) frames = frames + 1 end
        return said
    end
    local refused = "false A game can be saved in the folder of the saved games only."
    check("a game is saved", Save(GetSpecialFilePath(me, "Own Files", "SaveGame")), "true")
    check("and is there", GetSpecialFileInfo(me, "Own Files", "SaveGame") and true, true)
    check("a campaign's kind too", Save(GetSpecialFilePath(me, "Own Files", "CampaignSave")), "true")
    check("and is there", GetSpecialFileInfo(me, "Own Files", "CampaignSave") and true, true)
    check("a name with a dot and other letters", Save(GetSpecialFilePath(me, "v1.2 \195\188", "SaveGame")), "true")
    check("and is there", GetSpecialFileInfo(me, "v1.2 \195\188", "SaveGame") and true, true)
    CopyCurrentReplay(me, "Own Files")
    check("this game's replay is kept", GetSpecialFileInfo(me, "Own Files", "Replay") and true, true)

    local back = string.gsub(saves, "/", "\\")
    local paths = {
        saves .. "../elsewhere.SCFASaveGame",
        saves .. me .. "/../../elsewhere.SCFASaveGame",
        saves .. me .. "/../elsewhere.SCFASaveGame",
        back .. me .. "\\..\\..\\elsewhere.SCFASaveGame",
        saves .. me .. "/deeper/elsewhere.SCFASaveGame",
        saves .. "elsewhere.SCFASaveGame",
        saves .. ".. /elsewhere.SCFASaveGame",
        saves .. ".../elsewhere.SCFASaveGame",
        saves .. " /elsewhere.SCFASaveGame",
        saves .. me .. "/elsewhere.txt",
        saves .. me .. "/elsewhere",
        saves .. me .. "/elsewhere.SCFASaveGame.txt",
        saves .. me .. "/elsewhere.SCFASaveGame.",
        saves .. me .. "/elsewhere.SCFASaveGame ",
        saves .. me .. "/elsewhere.txt:x.SCFASaveGame",
        saves .. me .. "/elsewhere.SCFAReplay",
        saves .. me .. "/.SCFASaveGame",
        saves .. me .. "/ .SCFASaveGame",
        replays .. me .. "/elsewhere.SCFASaveGame",
        string.gsub(saves, "/$", "") .. "2/" .. me .. "/elsewhere.SCFASaveGame",
        "elsewhere.SCFASaveGame",
        "C:elsewhere.SCFASaveGame",
        "//localhost/elsewhere/elsewhere.SCFASaveGame",
        "",
    }
    for i, path in paths do
        check("no save as " .. path, Save(path), refused)
        if said == refused then check("no load of it", tostring(LoadSavedGame(path)), "false") end  -- (else it loads, and all begins again)
    end

    -- a replay outside the folder: not kept there, not found, not started, not removed
    local root = string.gsub(replays, "replays/$", "")
    local bait = root .. "bait.SCFAReplay"
    check("(a file beside the folders)", moho64ui_WriteFileForTests(bait, "bait"), true)
    for _, name in { {me, "../../elsewhere"}, {me, "..\\..\\elsewhere"}, {"..", "elsewhere"}, {"../..", "elsewhere"}, {".", "elsewhere"},
                     {me, "elsewhere.txt:x"}, {"C:", "elsewhere"}, {me .. "/deeper", "elsewhere"}, {"", "elsewhere"} } do
        CopyCurrentReplay(name[1], name[2])
        check("nothing kept as " .. name[1] .. " / " .. name[2], GetSpecialFileInfo(name[1], name[2], "Replay"), false)
    end
    for _, name in { {me, "../../bait"}, {me, "..\\..\\bait"}, {"..", "bait"}, {"../replays/..", "bait"} } do
        check("no word of " .. name[1] .. " / " .. name[2], GetSpecialFileInfo(name[1], name[2], "Replay"), false)
        RemoveSpecialFile(name[1], name[2], "Replay")
    end
    check("a replay outside is not started", LaunchReplaySession(bait), false)
    for _, profile in { "", ".", "..", " ", ". .", me .. "/..", "../savegames", "..\\replays", "*", "C:", me .. ".", me .. " " } do RemoveProfileDirectories(profile) end
    check("the saved game is still there", GetSpecialFileInfo(me, "Own Files", "SaveGame") and true, true)
    check("the replay too", GetSpecialFileInfo(me, "Own Files", "Replay") and true, true)
    check("and the file beside the folders", moho64ui_PngInfo(bait) == nil and io.open(bait, "rb") ~= nil, true)

    RemoveSpecialFile(me, "v1.2 \195\188", "SaveGame")
    check("a saved game is removed as before", GetSpecialFileInfo(me, "v1.2 \195\188", "SaveGame"), false)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
