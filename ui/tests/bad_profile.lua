-- A game under a profile whose name can be no folder's (own_files.sh writes one that is no UTF-8 into the preferences, and
-- one with a device's name): the game runs, and keeps no replay under it.
ForkThread(function()
    WaitSeconds(3)
    local name = import("/lua/user/prefs.lua").GetCurrentProfile().Name
    LOG("TEST " .. ((name == "\255" or name == "NUL") and "ok   " or "FAIL ") .. "the profile is the one meant, " .. string.len(name) .. " long")
    CopyCurrentReplay(name, "elsewhere")
    local kept = GetSpecialFileInfo(name, "elsewhere", "Replay")
    LOG("TEST " .. (kept and "FAIL " or "ok   ") .. "no replay is kept for it")
    LOG("TEST done: " .. ((name == "\255" or name == "NUL") and not kept and 0 or 1) .. " failed")
    ExitApplication()
end)
