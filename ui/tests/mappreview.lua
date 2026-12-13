-- The pictures map files carry (MapPreview:SetTextureFromMap): taken from every map there is, with only the start of
-- the file read (2026-12-13; a map may be 150 MB). With MOHO64UI_MAPHEAD_CHECK set the program reads each map whole as
-- well and logs a line "MAPHEAD <map>: the same | read whole | DIFFERS": the suite's job counts those.
--   MOHO64UI_MAPHEAD_CHECK=1 moho64ui --init <init.lua> --prefs <a copy> --stage setup --no-world --lua ui/tests/mappreview.lua --frames 3000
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
ForkThread(function()
    WaitSeconds(0.5)
    local MapPreview = import("/lua/ui/controls/mappreview.lua").MapPreview
    local preview = MapPreview(GetFrame(0))
    local maps = DiskFindFiles("/maps", "*.scmap")
    local without, lost = 0, 0  -- (lost: no picture from a file that is more than a placeholder of a few bytes)
    for _, file in maps do
        if not preview:SetTextureFromMap(file) then
            without = without + 1
            local size = (DiskGetFileInfo(file) or {}).SizeBytes or 0
            if size > 1000 then lost = lost + 1 end
            LOG("TEST note no picture in " .. file .. " (" .. size .. " bytes)")
        end
        WaitFrames(1)
    end
    LOG("TEST note " .. table.getn(maps) .. " maps, " .. without .. " without a picture")
    check("there are maps with a picture", table.getn(maps) - without > 0, true)
    check("every real map has its picture", lost, 0)
    check("a map that is not there has no picture", preview:SetTextureFromMap("/maps/no such map/no such map.scmap"), false)
    preview:Destroy()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
