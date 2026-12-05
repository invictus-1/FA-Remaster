-- The remastered loading screens (Chris, 2026-12-04; ui/data/hook/lua/ui/game/gamemain.lua RemasterLoadScreen, the
-- option "Loading Screens" in the Interface tab, the pictures at /remaster_ui/loading/ from <remasters>/_ui/export/moho64:
-- ui/app/main.cpp). The same file serves both states: in the front end it sets the profile's LoadingFaction and the
-- option, launches a skirmish (as ui/tests/loading.lua does) and looks at the loading screen in the frame it shows
-- (headless the load is done behind it at once: one frame, in which nothing is stepped, so the window's sizes are tried
-- there and the cover laid again by the still's own frame step); in the game it looks at FAF's "IN TRANSIT" cover at
-- once (it fades from 1.5 s of frames on). For each: which file is shown, and for a remastered picture the cover: the
-- bitmap the window's size at (0, 0), the texels shown (the window's shape out of 3840 x 2160, centred) at five window
-- sizes, 16:9, 21:9, 16:10, 5:4 and 4K, and where the lines lie against the emblem (the art: emblem centre x 1920, y 1048,
-- ring to radius 389, its read-out column above the ring up to y 539).
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --size 1920x1080 --quiet --no-world
--            --remasters <root> --lua ui/tests/loadscreen.lua --game-lua ui/tests/loadscreen.lua --frames 600
--            --log out.log -- /loadcase <case> [/loadpics <folder>]
-- Cases: cybran (the remastered FILM, cybran_load.sfd, the root must hold it: during the load the film, looping, laid
-- as a cover at the five sizes and a short window, 1280x720, the still under it until its first picture, gone once it
-- has one; the IN TRANSIT cover the still), cybran_still (a root with only cybran_load.dds: the still as before the
-- films, at the six sizes), cybran_nomovie (the film's root, with `-- /nomovie` given: the film does not open, the
-- still instead), cybran_s15 and cybran_s2 (as cybran with the interface at 150 % and 200 %: the profile's ui_scale),
-- uef, aeon, seraphim (the remastered still of each at 1920x1080, or its film where the root holds one), missing (UEF
-- with a remasters root that holds no uef_load.dds: the original's film and cover), off (Cybran with the option on
-- Original: the original's). The lines (FAF's IN TRANSIT and tip, our two) over a remastered picture or film: each under
-- the one before, the first under the emblem (or, in too short a window, all as low as fits), the last inside the
-- window. With /loadpics, pictures of the interface (moho64ui_InterfacePng, over black: no world) go there:
-- <case>_loading_<size>.png, <case>_transit_<size>.png.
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

-- (the dialect's table.concat takes strings only)
local function join(t, sep)
    local out = {}
    for i = 1, table.getn(t) do out[i] = tostring(t[i]) end
    return table.concat(out, sep)
end

local case = (GetCommandLineArg("/loadcase", 1) or {})[1] or "cybran"
local pics = (GetCommandLineArg("/loadpics", 1) or {})[1]
-- file: the remastered still (RemasterLoadingPicture, the IN TRANSIT cover's); film: the remastered film 'must' be there
-- (RemasterLoadingFilm), 'maybe' (where the root holds one: the factions whose films are still to come) or false;
-- nomovie: the run is given /nomovie (no film opens).
local cases = {
    cybran = { faction = 3, option = 'remastered', file = '/remaster_ui/loading/cybran_load.dds', film = 'must', sizes = 'all' },
    cybran_still = { faction = 3, option = 'remastered', file = '/remaster_ui/loading/cybran_load.dds', film = false, sizes = 'all' },
    cybran_nomovie = { faction = 3, option = 'remastered', file = '/remaster_ui/loading/cybran_load.dds', film = 'must', nomovie = true },
    uef = { faction = 1, option = 'remastered', file = '/remaster_ui/loading/uef_load.dds', film = 'maybe' },
    aeon = { faction = 2, option = 'remastered', file = '/remaster_ui/loading/aeon_load.dds', film = 'maybe' },
    seraphim = { faction = 4, option = 'remastered', file = '/remaster_ui/loading/seraphim_load.dds', film = 'maybe' },
    missing = { faction = 1, option = 'remastered', file = false, film = false, original = 'uef_load.dds' },
    off = { faction = 3, option = 'original', file = false, film = false, original = 'cybran_load.dds' },
    -- (the interface at 150 % and 200 %: the profile's ui_scale, the game's state reads it; the front end's set too)
    cybran_s15 = { faction = 3, option = 'remastered', file = '/remaster_ui/loading/cybran_load.dds', film = 'must', sizes = 'all', scale = 1.5 },
    cybran_s2 = { faction = 3, option = 'remastered', file = '/remaster_ui/loading/cybran_load.dds', film = 'must', sizes = 'all', scale = 2 },
}
local want = cases[case]
-- the film's file where the case has one (its name the still's with .sfd), and whether it is in the root (looked at
-- here directly, not by the hook's rule)
local filmFile = want and want.file and (string.gsub(want.file, '%.dds$', '') .. '.sfd')
local filmThere = filmFile and DiskGetFileInfo(filmFile) and true or false
local filmShown = want and (want.film == 'must' or (want.film == 'maybe' and filmThere)) and not want.nomovie
-- the sizes, and the texels of 3840 x 2160 a cover shows in each (worked out here by hand, not by the hook's rule)
local sizes = {
    { 1920, 1080, '1920x1080', { 0, 0, 3840, 2160 } },
    { 2560, 1080, '2560x1080', { 0, 270, 3840, 1890 } },   -- (21:9: 3840 x 1620, the top and the bottom cut)
    { 1920, 1200, '1920x1200', { 192, 0, 3648, 2160 } },   -- (16:10: 3456 x 2160, the sides cut)
    { 1280, 1024, '1280x1024', { 570, 0, 3270, 2160 } },   -- (5:4: 2700 x 2160)
    { 3840, 2160, '3840x2160', { 0, 0, 3840, 2160 } },
    { 1280, 720, '1280x720', { 0, 0, 3840, 2160 } },       -- (a short window: where the lines may not fit under the emblem)
}

local function picture(name)
    if not pics then return end
    local path = pics .. "/" .. case .. "_" .. name .. ".png"
    LOG("TEST note picture " .. path .. (moho64ui_InterfacePng(path) and "" or " NOT written"))
end

-- the bitmaps below `root` whose texture's name holds `part` (lower case)
local function bitmapsWith(root, part)
    local found = {}
    root:ApplyFunction(function(c)
        local t = c._filename and c._filename._texture and c._filename._texture()
        if type(t) == 'string' and string.find(string.lower(t), part, 1, true) and not IsDestroyed(c) then table.insert(found, c) end
    end)
    return found
end

-- the text controls below `root` that show something, with their places
local function texts(root)
    local found = {}
    root:ApplyFunction(function(c)
        if c.GetText and not IsDestroyed(c) and not c:IsHidden() and (c:GetText() or '') ~= '' then
            table.insert(found, c)
        end
    end)
    return found
end

-- the movies below `root` (the game's Movie controls: a MovieWidth)
local function moviesIn(root)
    local found = {}
    root:ApplyFunction(function(c)
        if c.MovieWidth and not IsDestroyed(c) then table.insert(found, c) end
    end)
    return found
end

-- the cover of a remastered picture (or film: `tw` x `th`, its size; else 3840 x 2160) at each size: the bitmap the
-- window's size, the texels shown; the lines' places against the emblem (in the window's pixels), logged; the picture
-- taken. `relay`: lays the cover again for the window's new size as a frame step does. The texels expected are the
-- table's (by hand, of 3840 x 2160) scaled to the picture's width, which must come out whole.
local function coverAtSizes(bitmap, what, relay, list, tw, th)
    local main = import("/lua/ui/game/gamemain.lua")
    tw, th = tw or 3840, th or 2160
    for _, s in list do
        local W, H, name = s[1], s[2], s[3]
        local texels = {}
        for i = 1, 4 do texels[i] = s[4][i] * tw / 3840 end
        check(what .. " at " .. name .. ": the hand-made texels scale to " .. tw .. " x " .. th .. " whole",
            texels[1] == math.floor(texels[1]) and texels[2] == math.floor(texels[2]) and texels[3] == math.floor(texels[3])
            and texels[4] == math.floor(texels[4]), true)
        moho64ui_Resize(W, H)
        relay(bitmap)
        check(what .. " at " .. name .. ": the bitmap at (0, 0)", bitmap.Left() .. "," .. bitmap.Top(), "0,0")
        check(what .. " at " .. name .. ": the bitmap over the whole window", (bitmap.Right() - bitmap.Left()) .. "x" .. (bitmap.Bottom() - bitmap.Top()), W .. "x" .. H)
        local cover = main.RemasterLoadScreen.cover
        check(what .. " at " .. name .. ": laid for this window", cover and join(cover.window, "x"), W .. "x" .. H)
        check(what .. " at " .. name .. ": the texels shown (the window's shape, centred, the rest cut off)",
            cover and join(cover.texels, ","), join(texels, ","))
        -- the emblem in the window: centre and ring, the read-out column's top
        local t = cover and cover.texels or texels
        local scale, k = H / (t[4] - t[2]), th / 2160  -- (the art's places are of 3840 x 2160: k to the picture's)
        local cy, ring, column = (1048 * k - t[2]) * scale, 389 * k * scale, (539 * k - t[2]) * scale
        local ringBottom = cy + ring
        LOG(string.format("TEST note %s at %s: the emblem's centre y %.0f, ring %.0f..%.0f, read-out column from y %.0f; the halo to y %.0f",
            what, name, cy, cy - ring, ringBottom, column, cy + 900 * k * scale))
        -- the lines (in the order made: FAF's IN TRANSIT, its tip, ours), each under the one before without overlap,
        -- the first under the emblem, the last inside the window; where the window is too short for that, the lines as
        -- low as fits (the last 8 above the window's bottom): said so
        local lines = texts(bitmap)
        local before, squeezed = false, false
        if lines[1] then squeezed = lines[table.getn(lines)].Bottom() >= H - 8 - 1 and lines[1].Top() < ringBottom end
        for i, line in lines do
            local top, bottom, text = line.Top(), line.Bottom(), line:GetText()
            LOG(string.format("TEST note %s at %s: the line \"%s\" at y %.0f..%.0f (%s)", what, name, string.sub(text, 1, 40), top, bottom,
                top >= ringBottom and "under the emblem" or bottom <= column and "above the read-out column" or "ON THE EMBLEM"))
            local short = string.sub(text, 1, 18)
            if i == 1 then
                check(what .. " at " .. name .. ": \"" .. short .. "\" under the emblem" .. (squeezed and " (no room: as low as fits)" or ""),
                    top >= ringBottom or squeezed, true)
            else
                check(what .. " at " .. name .. ": \"" .. short .. "\" under the line before, not on it", top >= before, true)
            end
            before = bottom
        end
        if lines[1] then
            check(what .. " at " .. name .. ": the last line inside the window", lines[table.getn(lines)].Bottom() <= H, true)
            if squeezed then LOG("TEST note " .. what .. " at " .. name .. ": too short a window for the lines under the emblem: as low as fits") end
        end
        picture(what .. "_" .. name)
    end
    moho64ui_Resize(1920, 1080)
    relay(bitmap)
end

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitFrames(2)
        check("the case is known", want ~= nil, true)
        if not want then LOG("TEST done: " .. failed .. " failed") return end
        -- the option's row (the Interface tab, under FA Remastered)
        local row = false
        for _, item in import("/lua/options/options.lua").options.ui.items do
            if item.key == 'remaster_loading_screens' then row = item end
        end
        check("the Interface tab has the row Loading Screens", row and row.title, "Loading Screens")
        check("its default is Remastered", row and row.default, 'remastered')
        check("its two states", row and (row.custom.states[1].key .. "," .. row.custom.states[2].key), "remastered,original")
        local Prefs = import("/lua/user/prefs.lua")
        check("a profile that never chose: Remastered", Prefs.GetOption('remaster_loading_screens'), 'remastered')
        Prefs.SetToCurrentProfile('LoadingFaction', want.faction)
        local options = Prefs.GetFromCurrentProfile('options') or {}
        options.remaster_loading_screens = want.option
        if want.scale then
            options.ui_scale = want.scale
            import("/lua/maui/layouthelpers.lua").SetPixelScaleFactor(want.scale)
        end
        Prefs.SetToCurrentProfile('options', options)
        check("the option as this case wants", Prefs.GetOption('remaster_loading_screens'), want.option)
        local main = import("/lua/ui/game/gamemain.lua")
        check("the picture chosen before the launch", main.RemasterLoadingPicture(), want.file)
        if want.film == 'must' then check("the case's root holds the film " .. tostring(filmFile), filmThere, true) end
        if want.film == 'maybe' then LOG("TEST note the root " .. (filmThere and "holds" or "holds no") .. " film " .. filmFile) end
        check("the film chosen before the launch", main.RemasterLoadingFilm(), (want.film and filmThere) and filmFile or false)
        check("the run is given /nomovie as the case wants", GetCommandLineArg("/nomovie", 0) and true or false, want.nomovie or false)
        -- the rule of the cover's texels by itself
        local function rule(w, h) return join({ main.RemasterCoverTexels(3840, 2160, w, h) }, ",") end
        for _, s in sizes do check("the cover's rule at " .. s[3], rule(s[1], s[2]), join(s[4], ",")) end
        check("the cover's rule for a picture of another shape (1280 x 1024 in 1920 x 1080)",
            join({ main.RemasterCoverTexels(1280, 1024, 1920, 1080) }, ","), "0,152,1280,872")

        local LobbyComm = import("/lua/ui/lobby/lobbyComm.lua")
        local lobby = LobbyComm.CreateLobbyComm("None", 0, "Tester", nil, nil)
        lobby:HostGame()
        lobby:LaunchGame({
            GameOptions = { ScenarioFile = "/maps/scmp_009/scmp_009_scenario.lua", FogOfWar = "explored", Victory = "demoralization",
                            CheatsEnabled = "false", GameSpeed = "normal", UnitCap = "1000", Share = "ShareUntilDeath" },
            PlayerOptions = {
                [1] = { PlayerName = "Tester", Human = true, Faction = want.faction, StartSpot = 1, Team = 1, PlayerColor = 1, ArmyColor = 1,
                        OwnerID = "0", AIPersonality = "", Civilian = false, ObserverListIndex = -1 },
                [2] = { PlayerName = "AI", Human = false, Faction = 3, StartSpot = 2, Team = 1, PlayerColor = 2, ArmyColor = 2,
                        OwnerID = "0", AIPersonality = "medium", Civilian = false, ObserverListIndex = -1 },
            },
            Observers = {}, GameMods = {},
        })
        WaitFrames(1)
        -- the loading screen, its one frame
        check("the loading screen shows (the world loading)", WorldIsLoading(), true)
        local loading = main.RemasterLoadScreen.loading
        check("during the load: " .. (filmShown and "the remastered film" or want.file and "the remastered picture" or "the original's film"),
            loading, filmShown and filmFile or want.file or "film")
        local stills = bitmapsWith(GetFrame(0), "/remaster_ui/loading/")
        local movies = moviesIn(GetFrame(0))
        -- the stand-ins for the lines (below `root`): FAF's tip line given its longest tip, our two made by the screen's
        -- own maker
        local function standIns(root)
            -- (for the pictures and the lines' places: stand-ins for what the load's own threads write in a longer
            -- load, which headless has no frame for: FAF's tip line (its longest tip), and our two lines laid by
            -- the screen's own maker, RemasterLoadLine.lay)
            local longest = ""
            for _, tip in import("/lua/ui/help/loadingtips.lua").Tips do
                if string.len(LOC(tip)) > string.len(longest) then longest = LOC(tip) end
            end
            local tips = 0
            root:ApplyFunction(function(c)
                if c.GetText and c ~= root and (c:GetText() or '') == '' then c:SetText(longest) tips = tips + 1 end
            end)
            LOG("TEST note stand-ins: FAF's tip line given its longest tip (" .. tips .. " line), our two lines made")
            for _, l in { { 300, "Loading (2 of 5): setting up the battlefield" },
                          { 326, "Preparing graphics (once after an install or an update): 14 shaders so far" } } do
                main.RemasterLoadLine.lay(l[1]):SetText(l[2])
            end
        end
        if filmShown then
            -- the remastered film: the game's one Movie, opened, with a picture, laid as a cover; the still under it
            -- (a lower Depth) until the film's frame step has seen its first picture, then gone
            check("one movie on the screen (the remastered film)", table.getn(movies), 1)
            local film = movies[1]
            if film then
                local fw, fh = film.MovieWidth(), film.MovieHeight()
                LOG("TEST note the film is " .. fw .. " x " .. fh .. " at " .. film:GetFrameRate() .. " pictures a second, " .. film:GetNumFrames() .. " pictures")
                check("the film opened", film:IsLoaded(), true)
                check("the film's shape 16:9 (the still's)", fw * 9 == fh * 16, true)
                local has, converted = moho64ui_MovieShown(film)
                check("the film has its first picture (decoded as it opens)", has, true)
                check("the still laid under the film", main.RemasterLoadScreen.under, want.file)
                if stills[1] then
                    -- (the film's frame step not run yet: the still is there, under the film, over the window)
                    local still = stills[1]
                    LOG("TEST note the still is still under the film (its frame step not run yet)")
                    check("the still under the film (a lower Depth)", still.Depth() < film.Depth(), true)
                    check("the still over the whole window", still.Left() .. "," .. still.Top() .. " " .. (still.Right() - still.Left()) .. "x" .. (still.Bottom() - still.Top()), "0,0 1920x1080")
                    check("not taken away yet", main.RemasterLoadScreen.stillLeft, false)
                    film:OnFrame(0)  -- (the film's frame step, as the next frame runs it)
                end
                check("the still gone once the film has its picture", table.getn(bitmapsWith(GetFrame(0), "/remaster_ui/loading/")), 0)
                check("taken away when the film had turned a picture into pixels", (main.RemasterLoadScreen.stillLeft or 0) >= 1, true)
                standIns(film)
                local list = want.sizes == 'all' and sizes or { sizes[1] }
                coverAtSizes(film, "loading film", function(b) b:OnFrame(0) end, list, fw, fh)
                -- the film moves on: a step of a second turns pictures into pixels and changes the picture
                local made, changed = moho64ui_MovieStep(film, 1)
                check("the film moves on (a second's step changes its picture)", changed, true)
            end
        elseif want.file then
            check("no movie on the screen (the still in the film's place)", table.getn(movies), 0)
            check("no still laid under a film", main.RemasterLoadScreen.under, false)
            check("one remastered still on the screen", table.getn(stills), 1)
            local still = stills[1]
            if still then
                check("its texture's size (border 0)", still.BitmapWidth() .. "x" .. still.BitmapHeight(), "3840x2160")
                standIns(still)
                local list = want.sizes == 'all' and sizes or { sizes[1] }
                coverAtSizes(still, "loading", function(b) b:OnFrame(0) end, list)
            end
        else
            check("no remastered still on the screen", table.getn(stills), 0)
            check("nothing laid as a cover", main.RemasterLoadScreen.cover, false)
            check("one movie on the screen (the original's film)", table.getn(movies), 1)
            for _, line in texts(GetFrame(0)) do
                LOG("TEST note the line \"" .. line:GetText() .. "\" at y " .. line.Top())
                if string.find(line:GetText(), "IN TRANSIT", 1, true) then
                    check("the original's IN TRANSIT line at FAF's own place (200 below the middle)", line.Top(),
                        math.floor((1080 - line.Height()) * 0.5 + 200))
                end
            end
            picture("loading_1920x1080")
        end
        if failed > 0 then LOG("TEST done: " .. failed .. " failed (in the front end)") end
    end)
else
    ForkThread(function()
        local main = import("/lua/ui/game/gamemain.lua")
        check("in the game: the IN TRANSIT cover's picture", main.RemasterLoadScreen.transit, want.file or "original")
        check("in the game: the interface's scale", import("/lua/maui/layouthelpers.lua").GetPixelScaleFactor(), want.scale or 1)
        if want.file then
            local covers = bitmapsWith(GetFrame(0), "/remaster_ui/loading/")
            check("one remastered cover over the screen", table.getn(covers), 1)
            local cover = covers[1]
            if cover then
                check("the cover over the game's panels (FAF's depth 200)", cover.Depth(), 200)
                check("not faded yet", cover:GetAlpha(), 1)
                local list = want.sizes == 'all' and sizes or { sizes[1] }
                coverAtSizes(cover, "transit", function(b) b:OnFrame(0) end, list)
            end
        else
            local originals = bitmapsWith(GetFrame(0), want.original)
            check("the original's cover (" .. want.original .. ") over the screen", table.getn(originals), 1)
            check("no remastered cover", table.getn(bitmapsWith(GetFrame(0), "/remaster_ui/")), 0)
            local cover = originals[1]
            if cover then
                check("stretched over the window as the original's (no cover laid)", main.RemasterLoadScreen.cover, false)
                for _, line in texts(cover) do
                    check("the original's IN TRANSIT line at FAF's own place (200 below the middle)", line.Top(),
                        math.floor((1080 - line.Height()) * 0.5 + 200))
                end
                check("the bitmap over the whole window", cover.Left() .. "," .. cover.Top() .. " " .. (cover.Right() - cover.Left()) .. "x" .. (cover.Bottom() - cover.Top()), "0,0 1920x1080")
            end
            picture("transit_1920x1080")
        end
        LOG("TEST done: " .. failed .. " failed")
    end)
end
