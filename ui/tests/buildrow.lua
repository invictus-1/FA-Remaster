-- A row of buildings drawn with the mouse, and a template at the mouse, by the original's rules (FA exe 0x823220,
-- 0x852c10, 0x40dad0, 0x579300): the row runs between the cells of the press and of the release in steps of the
-- building's larger side, as many as whole steps fit; a template hangs at the mouse by its first building.
-- Run it like templates.lua (a game with cheats on), with --frames 3000.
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
    WaitSeconds(8)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local CM = import("/lua/ui/game/commandmode.lua")
    local cdr = GetArmyAvatars()[1]
    local c = cdr:GetPosition()
    local x, z = math.floor(c[1]), math.floor(c[3])
    UIZoomTo({cdr}, 0)
    WaitSeconds(1)
    GetCamera("WorldCamera"):SnapTo(c, nil, 90)
    WaitSeconds(0.5)
    local function ground(dx, dz)
        local at = {x + dx, GetMouseWorldPos and c[2], z + dz}
        return view:Project(at)
    end
    -- draws a row of `name` between two places beside the commander; the sites ordered, from the first one's place
    local function row(name, ax, az, bx, bz, template)
        SelectUnits({cdr})
        IssueCommand("UNITCOMMAND_Stop")
        WaitSeconds(0.4)
        SelectUnits({cdr})
        CM.StartCommandMode("build", {name = name})
        if template then SetActiveBuildTemplate(template) end
        local a, b = ground(ax, az), ground(bx, bz)
        moho64ui_MouseMove(a.x, a.y)
        WaitSeconds(0.1)
        local from = GetMouseWorldPos()
        moho64ui_MouseButton("Left", true, a.x, a.y)
        WaitSeconds(0.1)
        moho64ui_MouseMove(b.x, b.y)
        WaitSeconds(0.1)
        local to = GetMouseWorldPos()
        moho64ui_MouseButton("Left", false, b.x, b.y)
        WaitSeconds(0.8)
        local sites = {}
        for _, o in cdr:GetCommandQueue() or {} do
            if o.type == "BuildMobile" then table.insert(sites, o.position) end
        end
        CM.EndCommandMode(true)
        local text = ""
        for _, at in sites do text = text .. " " .. (at[1] - x) .. "," .. (at[3] - z) end
        LOG("TEST note " .. name .. " at" .. text)
        return sites, from, to
    end
    local function steps(sites)
        local text = ""
        for i = 2, table.getn(sites) do
            text = text .. (i > 2 and " " or "") .. (sites[i][1] - sites[i - 1][1]) .. "," .. (sites[i][3] - sites[i - 1][3])
        end
        return text
    end

    -- power generators (two by two with their skirt, a footprint of one cell)
    local s, from, to = row("ueb1101", 6.5, 10.5, 13.5, 10.5)
    LOG("TEST note the mouse from " .. from[1] .. "," .. from[3] .. " to " .. to[1] .. "," .. to[3])
    check("seven cells hold three whole steps: four generators side by side", steps(s), "2,0 2,0 2,0")
    s = row("ueb1101", 6.5, 15.5, 12.5, 18.5)  -- (not where the first row was: the commander has begun a generator there)
    check("a row at an angle: the same step along its long side, each at the nearest cell", table.getn(s), 4)
    local along = true
    for i = 2, table.getn(s) do along = along and s[i][1] - s[i - 1][1] == 2 end
    check("two cells further each time", along, true)
    -- walls (one by one): closer than any other, and many
    s = row("ueb5101", -14.5, 12.5, 15.5, 12.5)
    local n = table.getn(s)
    check("a wall of thirty steps, from the press to the release", s[n] and s[n][1] - s[1][1], 30)
    check("a wall on every cell but the deposit's between", n >= 25 and n <= 31, true)

    -- a template whose first building is a land factory: it stands round the mouse as a factory placed alone does not
    -- quite: by its near corner (its footprint's half back from the mouse, then the cell's middle)
    local bp = __blueprints["ueb0101"]
    local size = math.ceil(bp.Footprint and bp.Footprint.SizeX or bp.SizeX)
    local shift = math.mod(size, 2) == 1 and 0 or 0.5
    s, from = row("ueb0101", 14.5, -12.5, 14.5, -12.5, {10, 8, {"ueb0101", 1, shift, shift}, {"ueb1101", 2, shift + 5, shift}})
    LOG("TEST note a factory of " .. size .. " cells at " .. (s[1] and s[1][1] .. "," .. s[1][3] or "nowhere") .. ", the mouse at " .. from[1] .. "," .. from[3])
    check("both of the template's buildings are ordered", table.getn(s), 2)
    if s[1] then
        local want = math.floor(from[1] - size / 2 + 0.5) + 0.5 + shift
        check("the first by its near corner", s[1][1], want)
    end

    -- a very long row while it is drawn: what a frame costs with it
    local function frames()
        local t = GetSystemTimeSeconds()
        for i = 1, 60 do WaitFrames(1) end
        return (GetSystemTimeSeconds() - t) / 60 * 1000
    end
    SelectUnits({cdr})
    GetCamera("WorldCamera"):SnapTo(c, nil, 400)
    WaitSeconds(0.5)
    CM.StartCommandMode("build", {name = "ueb5101"})
    local a, b = view:Project({x - 200, c[2], z + 12}), view:Project({x + 150, c[2], z + 12})
    moho64ui_MouseMove(a.x, a.y)
    WaitSeconds(0.2)
    moho64ui_MouseButton("Left", true, a.x, a.y)
    WaitSeconds(0.2)
    local short = frames()
    local from = GetMouseWorldPos()
    moho64ui_MouseMove(b.x, b.y)
    WaitSeconds(0.2)
    local to = GetMouseWorldPos()
    LOG(string.format("TEST note a row of %d walls drawn: %.1f ms a frame, one alone %.1f ms", to[1] - from[1], frames(), short))
    CM.EndCommandMode(true)
    moho64ui_MouseButton("Left", false, b.x, b.y)
    WaitSeconds(0.5)
    LOG("TEST done: " .. failed .. " failed")
end)
