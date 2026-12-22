-- A replay and a saved game made with other game files than the ones played now (with FAF / without it: Chris,
-- 2026-12-22) are refused, and the game's own dialogs say why, once; a file of the same kind is not refused for that.
-- The front end, --lua ui/tests/other_files.lua -- /otherreplay <file> <whose> /othersave <file> <whose>
-- (<whose>: "faf", "plain", "original", or "none": it fits, and then nothing is opened, only the reason asked for).
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local starts = {
    faf = "This was played with FAF, and you are playing without it.",
    plain = "This was played without FAF, and you are playing with it.",
    original = "This was recorded with the original game.",
}

ForkThread(function()
    WaitSeconds(0.3)
    local UIUtil = import("/lua/ui/uiutil.lua")
    local shown, real = nil, UIUtil.ShowInfoDialog
    UIUtil.ShowInfoDialog = function(parent, text) shown = LOC(text) end
    local over = UIUtil.CreateScreenGroup(GetFrame(0), "other files test")
    local replay = GetCommandLineArg("/otherreplay", 2)
    if replay then
        local file, whose = replay[1], replay[2]
        local dialog = import("/lua/ui/dialogs/replay.lua")
        dialog.CreateDialog(over, true)
        dialog.DoReplayLaunch(file)
        check("the replay dialog says whose files a replay needs (" .. whose .. ")", shown and starts[whose] and string.sub(shown, 1, string.len(starts[whose])), starts[whose])
        LOG("TEST note shown: " .. tostring(shown))
        shown = nil
        dialog.DoReplayLaunch(string.gsub(file, "([^/]+)$", "not_there.SCFAReplay"))
        check("a replay refused for something else keeps the game's own words", shown and string.find(shown, "not_there", 1, true) ~= nil and not string.find(shown, "FAF", 1, true), true)
    end
    local save = GetCommandLineArg("/othersave", 2)
    if save then
        local file, whose = save[1], save[2]
        -- (the dialog as a player uses it, a name set and OK pressed; the file it then loads is the one given)
        import("/lua/ui/dialogs/saveload.lua").CreateLoadDialog(over, nil, "SaveGame")
        WaitFrames(3)
        local picker
        over:ApplyFunction(function(control)
            if control.DoSelectBehavior and control.SetFilename then picker = control end
        end)
        local realLoad = LoadSavedGame
        rawset(_G, "LoadSavedGame", function() return realLoad(file) end)
        shown = nil
        picker:SetFilename("Some Save")
        picker:DoSelectBehavior()
        WaitFrames(5)
        check("the load dialog says whose files a saved game needs (" .. whose .. ")", shown and starts[whose] and string.sub(shown, 1, string.len(starts[whose])), starts[whose])
        LOG("TEST note shown: " .. tostring(shown))
        shown = nil
        rawset(_G, "LoadSavedGame", function() return realLoad(file .. "_not_there") end)
        picker:DoSelectBehavior()
        WaitFrames(5)
        rawset(_G, "LoadSavedGame", realLoad)
        check("a save refused for something else keeps the game's own words", shown and not string.find(shown, "FAF", 1, true) and shown ~= "", true)
    end
    UIUtil.ShowInfoDialog = real
    LOG("TEST done: " .. failed .. " failed")
end)
