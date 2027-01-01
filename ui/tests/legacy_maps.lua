-- Legacy Map Look (remaster_legacy_maps): the world of a match on one of the game's own skirmish maps knows it, as the
-- profile has it ("/legacy" given: on; else off). Needs the world's picture:
--   moho64ui --stage setup --session <a match on SCMP_* or X1MP_*> --prefs <a copy> --game-lua ui/tests/legacy_maps.lua --screenshot x.png [-- /legacy]
ForkThread(function()
    WaitSeconds(6)  -- (past the opening cover, for the picture)
    moho64ui_PixelAt(200, 200)
    local want = GetCommandLineArg("/legacy", 0) and true or false
    local world = (moho64ui_DeviceState() or {}).world or {}
    local got = tostring(world.legacyCore) .. " " .. tostring(world.legacyMap) .. " " .. tostring(world.legacyCampaign)
    local ok = got == tostring(want) .. " " .. tostring(want) .. " false"
    LOG((ok and "TEST ok   " or "TEST FAIL ") .. "the map's look: " .. got)
    LOG("TEST done: " .. (ok and 0 or 1) .. " failed")
    ExitApplication()
end)
