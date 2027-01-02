-- FA Remastered: the first-start graphics check (Chris, 2026-10-18: "if the PC can't hold 60 fps, turn ray tracing
-- off first, then step the preset down, and say so once"; "Make sure it does a pop up asking if the player wants to
-- lower settings"). This program's own, not the original's (this file is a hook: the program reads it after the
-- game's /lua/ui/game/gamemain.lua, which stays as it is). Every remastered look starts on at its highest; once per
-- profile, in the player's first game (not a replay), when the game has settled, the graphics card's time per frame
-- of the world's picture is measured (the host's moho64ui_MeasureFrameCost: the median of 120 frames, the card's own
-- time, not the frame interval that vertical sync holds at the screen's rate). Above 16.7 ms (60 frames a second) a
-- dialog asks whether to lower the settings. Only on "Lower settings": Render Scale Balanced with FSR 3 goes first (Chris,
-- 2026-12-29: "balanced should be the norm"; in this match FSR 1 does it where the picture has anti-aliasing, FSR 3 from the next
-- one; options.lua's RemasterNextStep), then Ray Tracing off, then the Remastered
-- Preset one level at a time (options.lua's RemasterLowerStep), measured again after each step, until the card keeps
-- up or Low is reached (never Off, the original's look); then one note says what was changed. The changes go in as the
-- Options dialog's OK puts them in (optionslogic SetCurrent: each option's own `set`, the remaster_* console commands,
-- and the profile's options saved), so they stand as the player's own choice. Either way the profile's options then
-- hold remaster_first_start_check = 1 and the check never runs again for that profile. Without the host's measurement
-- (another program) nothing runs; a run without a window never finishes one (the card draws no frames), so it never
-- asks.
-- [speedtest] (ui/REQUESTS.md 97) With the main menu's first start's advice (/moho64ui/lua/firstadvice.lua): "Keep my
-- settings" there marks this check as done too (it never runs); "Use recommended" there (remaster_first_start_advice = 2, or 3 for
-- "Lower the settings", without the Render Scale):
-- this check measures as always and, where the card is still too slow, its question says "still".
local RemasterUIUtil = import("/lua/ui/uiutil.lua")
-- (the quick load's box says which map or mod is not here as it was, or whose game files the save needs: otherfiles.lua)
if UIUtil then UIUtil = import("/moho64ui/lua/otherfiles.lua").WithReason(UIUtil) end

-- What the check is doing and what it showed, for the tests: state 'waiting', 'measuring', 'asking', 'lowering',
-- 'fast' (no question), 'nothing' (slow, but nothing left to lower: no question), 'kept', 'lowered'; ms (the first
-- measurement), question and note (the dialogs' texts), dialog and noteDialog (the popups), steps (each step's
-- changes and the time measured after it).
RemasterFirstStart = { state = 'off', steps = {} }

local remasterCheckKey = 'remaster_first_start_check'
local remasterBudgetMs = 1000 / 60
local remasterLevelNames = --[[ [texts] ]] { [0] = "Off", "Low", "Medium", "High", "Ultra", "Custom" }

local function RemasterLog(text)
    LOG("FA Remastered: the first-start graphics check: " .. text)
end

-- The check has run for this profile: noted in its options (beside the Options menu's own keys; the menu's Reset
-- drops it with the rest, and the check then runs once more).
local function RemasterCheckDone()
    local Prefs = import("/lua/user/prefs.lua")
    local profileOptions = Prefs.GetFromCurrentProfile('options') or {}
    profileOptions[remasterCheckKey] = 1
    Prefs.SetToCurrentProfile('options', profileOptions)
    SavePreferences()
end

-- The card's milliseconds a frame: a new measurement, waited for (the host's frames give it).
local function RemasterMeasure()
    RemasterFirstStart.state = 'measuring'
    moho64ui_MeasureFrameCost()
    local ms
    repeat
        WaitSeconds(0.1)
        ms = moho64ui_FrameCost()
    until ms
    return ms
end

-- Render Scale Balanced first, then Ray Tracing off, then the Remastered Preset a level at a time, measured after each step;
-- then the note.
local function RemasterLower(ms, scaleNamed)
    local logic = import("/lua/options/optionslogic.lua")
    local looks = import("/lua/options/options.lua")
    RemasterFirstStart.state = 'lowering'
    local scaled, rayTracingOff, level = false, false, nil
    while ms > remasterBudgetMs do
        local current = logic.GetCurrent()
        local changes, stepLevel = looks.RemasterNextStep(current)
        -- (not without a word to a player who has turned a smaller Render Scale down: only where the question named it)
        if not changes or changes.remaster_upscale and not scaleNamed then break end
        if changes.remaster_upscale then scaled = true end
        for key, value in changes do current[key] = value end
        logic.SetCurrent(current)  -- (the Options dialog's OK: each changed option's `set`, then the profile saved)
        if changes.remaster_ray_tracing == 0 then rayTracingOff = true end
        level = stepLevel or level
        ms = RemasterMeasure()
        table.insert(RemasterFirstStart.steps, { changes = changes, ms = ms })
        RemasterLog(string.format("%s; the card now takes %.2f ms a frame",
            stepLevel and ("the Remastered Preset lowered to " .. remasterLevelNames[stepLevel]) or changes.remaster_upscale and "Render Scale set to Balanced, with FSR 3" or "Ray Tracing turned off", ms))
    end
    local named = logic.GetCurrent().remaster_preset
    local changed = {}
    if scaled then table.insert(changed, LOC("Render Scale is now Balanced")) end
    if rayTracingOff then table.insert(changed, LOC("Ray Tracing is now off")) end
    if level then
        if named == level then
            table.insert(changed, string.format(LOC("the Remastered Preset is at %s"), LOC(remasterLevelNames[level])))
        else
            table.insert(changed, string.format(LOC("the remastered looks are lowered to the %s level"), LOC(remasterLevelNames[level])))
        end
    end
    local text = string.format(LOC("To keep the game smooth, %s."), import("/moho64ui/lua/firstadvice.lua").Joined(changed)) .. " "
    if ms > remasterBudgetMs then
        text = text .. string.format(LOC("Your graphics card still takes %.0f ms a frame: Render Scale in Options > Remastered can make it faster."), ms) .. " "
    else
        text = text .. string.format(LOC("Your graphics card now takes %.0f ms a frame."), ms) .. " "
    end
    text = text .. LOC("Options > Remastered changes it back.")
    RemasterFirstStart.note = text
    RemasterFirstStart.state = 'lowered'
    RemasterLog(text)
    RemasterFirstStart.noteDialog = RemasterUIUtil.ShowInfoDialog(GetFrame(0), text, "<LOC _Ok>")
end

function RemasterFirstStartCheck()
    if not moho64ui_MeasureFrameCost or SessionIsReplay() then return end
    if (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {})[remasterCheckKey] then return end
    -- (settled: the loading screen is gone when the game's first frame runs this; the opening camera glide to the
    -- commander, StartupSequence above, is over after 2.5 s; and no cinematic shows)
    RemasterFirstStart.state = 'waiting'
    while GetGameTimeSeconds() < 5 or IsNISMode() do WaitSeconds(0.5) end
    local ms = RemasterMeasure()
    RemasterFirstStart.ms = ms
    if ms <= remasterBudgetMs then
        RemasterLog(string.format("the card takes %.2f ms a frame: fast enough for 60 frames a second", ms))
        RemasterCheckDone()
        RemasterFirstStart.state = 'fast'
        return
    end
    local logic, looks = import("/lua/options/optionslogic.lua"), import("/lua/options/options.lua")
    local first = looks.RemasterNextStep(logic.GetCurrent())
    local scale = first and first.remaster_upscale
    if not first then
        RemasterLog(string.format("the card takes %.2f ms a frame, but the remastered looks are as low as they go: no question", ms))
        RemasterCheckDone()
        RemasterFirstStart.state = 'nothing'
        return
    end
    while IsNISMode() do WaitSeconds(0.5) end
    local recommended = (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {}).remaster_first_start_advice
    recommended = recommended == 2 or recommended == 3
    local text = string.format(recommended and LOC("Even with the recommended settings, your graphics card still takes %.0f ms a frame; 60 frames a second need under 16.7.")
        or LOC("Your graphics card takes %.0f ms a frame; 60 frames a second need under 16.7."), ms) .. " " ..
        (scale and LOC("Lowering the settings keeps the game smooth: Render Scale Balanced goes first (the world is drawn a little smaller and sharpened up to your screen), then Ray Tracing goes off, then the Remastered Preset goes down one level at a time.")
            or LOC("Lowering the settings keeps the game smooth: Ray Tracing goes first, then the Remastered Preset one level at a time."))
    RemasterFirstStart.question = text
    RemasterFirstStart.state = 'asking'
    RemasterLog(string.format("the card takes %.2f ms a frame: asking", ms))
    -- (the game runs on behind it, as behind the game's own dialogs; Enter lowers, Escape keeps)
    RemasterFirstStart.dialog = RemasterUIUtil.QuickDialog(GetFrame(0), text,
        "Lower settings", function()
            RemasterLog("the player chose to lower the settings")
            RemasterCheckDone()
            ForkThread(RemasterLower, ms, scale)
        end,
        "Keep", function()
            RemasterLog("the player kept the settings")
            RemasterCheckDone()
            RemasterFirstStart.state = 'kept'
        end,
        nil, nil, true, { escapeButton = 2, enterButton = 1, worldCover = false })
end

-- FA Remastered: a game whose first beats ran behind the loading screen (the host sets moho64ui_aheadTick, the tick
-- the game's screen came at: Chris, 2026-10-28, "move M28's work into the load"; ui/app/game_session.h Aheadable).
-- FAF's StartupSequence (the rumble, a second's look at the start, the camera's one-second glide to the commander,
-- then tries to select it until game tick 50) was made for a screen at tick 1, its glide over before the commander
-- warps in at tick 30. Here it starts at once: the rumble and the glide as the screen comes, so the glide ends as the
-- warp-in begins, and the tries to select the commander go on until 50 ticks after the screen came. Ours; any other
-- game keeps FAF's own, and then, where nothing got selected, the same tries until 50 ticks after the panels were
-- first shown: FAF's end at game tick 50, the commander can be selected from about tick 51 on, and on a slow PC the
-- panels come at tick 42 (seen on a laptop, 2026-12-20: the game began with nothing selected).
local RemasterGameStartupSequence = StartupSequence
function StartupSequence(avatars)
    if rawget(_G, 'moho64ui_loadedGame') then  -- (a saved game loaded: the camera as it was, nothing selected)
        return import('/moho64ui/lua/savedgame.lua').RestoreCamera()
    end
    -- (Takumi's "Try in game": `/startView <x> <y> <z> <zoom>` after "--": the camera goes there instead of to the commander)
    local view = GetCommandLineArg('/startView', 4)
    if view and tonumber(view[4]) then
        local camera = GetCamera('WorldCamera')
        local settings = camera:SaveSettings()
        settings.Focus = Vector(tonumber(view[1]), tonumber(view[2]), tonumber(view[3]))
        settings.Zoom = tonumber(view[4])
        camera:RestoreSettings(settings)
        return
    end
    local from = rawget(_G, 'moho64ui_aheadTick')
    if not from then
        RemasterGameStartupSequence(avatars)
        if SessionIsReplay() or table.empty(avatars or {}) or import("/lua/ui/campaign/campaignmanager.lua").campaignMode then return end
        while not RemasterScreenShown do WaitSeconds(0.1) end
        local shown = GameTick()
        while table.empty(GetSelectedUnits() or {}) and GameTick() <= shown + 50 do
            if not gameUIHidden then
                SelectUnits(avatars)
                if not table.empty(GetSelectedUnits() or {}) then return end
            end
            WaitSeconds(0.1)
        end
        return
    end
    PlaySound(Sound { Bank = "AmbientTest", Cue = "AMB_Planet_Rumble_zoom" })
    UIZoomTo(avatars, 1)
    WaitSeconds(1.5)
    while true do
        WaitSeconds(0.1)
        if not gameUIHidden then
            SelectUnits(avatars)
            if not table.empty(GetSelectedUnits() or {}) then return end
        end
        if GameTick() > from + 50 then return end
    end
end

-- FA Remastered: the game's screen first shown (2026-12-18; /moho64ui/lua/savedgame.lua, ScreenShown: a loaded game's
-- selection, panels and chat go back then). A game's screen starts hidden (CreateGameInterface's HideGameUI('on')) and
-- its opening shows it (HideGameUI('off') once its panels have slid in); a campaign's is never hidden at the start, so
-- its first frame counts (OnFirstUpdate below). RemasterScreenShown: true from then on, so a hidden screen after it is
-- the player's own (HideGameUI) or a film's, not the opening's: a save keeps the player's.
-- (the loading screen's own HideGameUI('off') comes before there is a screen: not counted)
RemasterScreenShown = false
function RemasterFirstShown()
    if RemasterScreenShown or gameUIHidden or not GetGameParent() then return end
    RemasterScreenShown = true
    import("/moho64ui/lua/savedgame.lua").ScreenShown()
end
local RemasterGameHideGameUI = HideGameUI
function HideGameUI(state)
    RemasterGameHideGameUI(state)
    RemasterFirstShown()
end
-- The pictures of the panels a selection opens, read and decoded on another thread while the screen is made (ours, only
-- about time): the match's first selection read 71 of them in its frame, 5.4 ms of 19 (measured 2026-12-26), more on a
-- slower PC. The player's skin's panels, the orders as they first show, the faction's icons. Gives how many were asked for.
function RemasterPanelPicturesAhead()
    local prefetch = rawget(_G, 'moho64ui_PrefetchTextures')
    if not prefetch then return 0 end
    local files = {}
    local function Add(folder, pattern)
        for _, file in DiskFindFiles(folder, pattern) or {} do table.insert(files, file) end
    end
    local _, _, skin = string.find(import("/lua/ui/uiutil.lua").UIFile('/game/orders-panel/order-panel_bmp.dds'), '^(.*/)orders%-panel/')
    for _, folder in { 'orders-panel', 'unit-build-over-panel', 'construct-panel', 'construct-sm_btn', 'construct-tab_btn', 'construct-tech_btn' } do
        Add(skin .. folder, '*.dds')
    end
    Add('/textures/ui/common/game/orders', '*_btn_up.dds')
    Add('/textures/ui/common/game/orders', '*_btn_dis.dds')
    for _, folder in { 'unit_view_icons', 'unit-over' } do Add('/textures/ui/common/game/' .. folder, '*.dds') end
    -- (the build menus': the skin's faction's icons, the marks on them, the four grounds they stand on)
    local _, _, faction = string.find(skin, '/ui/(%a+)/')
    local letter = ({ uef = 'e', cybran = 'r', aeon = 'a', seraphim = 's' })[string.lower(faction or '')]
    if letter then
        for _, first in { 'u', 'x' } do Add('/textures/ui/common/icons/units', first .. letter .. '*_icon.dds') end
    end
    Add('/textures/ui/common/icons/units', '*_up.dds')
    Add('/textures/ui/common/game/strategicicons', '*_rest.dds')
    prefetch(files)
    return table.getn(files)
end
local RemasterGameCreateUI = CreateUI
function CreateUI(isReplay)
    RemasterScreenShown = false  -- (a new screen)
    local ok, why = pcall(RemasterPanelPicturesAhead)
    if not ok then WARN("FA Remastered: the panels' pictures could not be read ahead: " .. tostring(why)) end
    return RemasterGameCreateUI(isReplay)
end

-- FA Remastered: the replay timeline (ours: /moho64ui/lua/timeline.lua), made while a replay plays once the game's
-- screen is there (also after the timeline's jump back, which makes the interface anew). A replay that is a report
-- opened from the main menu (/moho64ui/lua/reportopen.lua, 2026-11-28) then goes to 30 s before the player's asking
-- and pauses there (the host says so once: a jump back's new interface does not go there again).
local RemasterGameOnFirstUpdate = OnFirstUpdate
function OnFirstUpdate()
    RemasterGameOnFirstUpdate()
    import("/moho64ui/lua/savedgame.lua").HoldViewsUnderCover()  -- (after the game's own unlock: a loaded game's views)
    RemasterFirstShown()  -- (a campaign's screen is never hidden at the start: shown now)
    ForkThread(RemasterFirstStartCheck)
    import("/moho64ui/lua/settingsline.lua").Create()
    import("/moho64ui/lua/retreat.lua").Create()
    if SessionIsReplay() and rawget(_G, 'moho64ui_ReplayTimeline') then
        import("/moho64ui/lua/timeline.lua").Create()
        local opened, why = pcall(function() return import("/moho64ui/lua/reportopen.lua").OnReplayStart() end)
        if not opened then WARN("FA Remastered: the opened report: " .. tostring(why)) end
        -- (the scripts of another version of FAF, 2027-01-02: a replay holds only the orders, and what comes of them is
        -- the scripts' doing. FAF's client gets the version a replay needs by itself; a replay opened here has the one
        -- that is installed.)
        local text
        local recorded, here = rawget(_G, 'moho64ui_ReplayFaf') and moho64ui_ReplayFaf(), nil
        if recorded and exists("/lua/version.lua") then
            local _, version = pcall(function() return tostring(import("/lua/version.lua").GetVersion()) end)
            here = version
        end
        if recorded and here and string.find(here, "^%d+$") and here ~= recorded then
            text = string.format(LOC("This replay was recorded with FAF %s, and you have FAF %s. It may play out differently."), recorded, here)
        end
        if rawget(_G, 'moho64ui_ReplayMapChanged') and moho64ui_ReplayMapChanged() then
            text = LOC("This map has changed since the replay was recorded. The replay may play out differently.")
        end
        if text then
            LOG("FA Remastered: " .. text)
            import("/lua/ui/game/textdisplay.lua").PrintToScreen({ text = text, size = 20, color = 'ffffd200', duration = 10, location = 'center' })
        end
    end
end

-- FA Remastered: a line on the loading screen when graphics are being prepared (ui/REQUESTS.md 58, 2026-11-27). A
-- first game after an install or an update takes longer: shaders are compiled where none came with the build, and the
-- card's driver makes its own pipelines for a set it has not seen (26 s measured on a first start, behind this
-- screen, which keeps moving). The original says nothing; a new player would wonder. While the renderer compiles
-- shaders the line counts them; once a load has lasted twelve seconds it says that the first game takes longer.
-- The game's own screen (LoadDialog, a local of this chunk) stays as it is; the line is its movie's child.
-- What is shown, for the tests: text (as shown, "" when none), looks (how often the thread looked).
-- Since 2026-11-27 (Chris, the ideas' number 7) a second line above it names the step of the load that is running:
-- "Loading (2 of 5): setting up the battlefield". What is shown, for the tests: step (the step's line, "" when none),
-- stepSeen (each step's number seen so far, in order).
RemasterLoadLine = { text = "", looks = 0, step = "", stepSeen = {} }

-- The load's steps as the host numbers them (moho64ui_LoadStep; ui/user/user_state.h Config::loadStep), in a
-- player's words.
RemasterLoadSteps = {  -- [texts]
    "reading the units and weapons",
    "setting up the battlefield",
    "preparing the interface",
    "starting the game",
    "drawing the map",
}

-- The step's line for the host's step number; "" for none (0, or a number this script does not know).
function RemasterLoadStepText(step)
    local name = RemasterLoadSteps[step or 0]
    if not name then return "" end
    return string.format(LOC("Loading (%d of %d): %s"), step, table.getn(RemasterLoadSteps), LOC(name))
end


-- The line's text for what the shader compiler says (`work`: moho64ui_ShaderWork's table or nil), the count at the
-- look before (`before`) and the seconds the load has lasted; "" for no line.
function RemasterLoadLineText(work, before, waited)
    if work and (work.compiling > 0 or work.compiled ~= before) and work.compiled + work.compiling > 0 then
        return string.format(LOC("Preparing graphics (once after an install or an update): %d shaders so far"), work.compiled)
    end
    if waited >= 12 then
        return LOC("Preparing graphics for this PC: the first game after an install or an update takes longer")
    end
    return ""
end

-- FA Remastered: the remastered loading screens (Chris, 2026-12-04, a first-release item; the option "Loading
-- Screens", Remastered by default: ui/data/hook/lua/options/options.lua; docs/ui-options-layout.md, "Loading Screens").
-- The visuals track draws each faction's picture at 3840 x 2160 (<remasters>/_ui/export/moho64/loading/<name>.dds, at
-- /remaster_ui/loading/ here: ui/app/main.cpp), <name> the faction's own loadingTexture in lower case (FAF's
-- /lua/factions.lua: '/UEF_load.dds' -> uef_load.dds), so a faction without one keeps the original's.
-- Where the original shows its faction's picture, the remastered one is shown in its place:
--   during the load: the game's screen plays the faction's film there (LoadDialog: /movies/<faction>_load.sfd,
--     stretched over the window, looping); the remastered film takes its place where the faction has one (<name> with
--     .sfd for .dds beside the still: Chris, 2026-12-04, "films, as the original", the visuals track's cybran_load.sfd
--     first), looping too, with the remastered still under it until the film has its first picture (no black frame
--     between); else the remastered still takes the film's place; the lines over it as over the film;
--   after the load: StopLoadingDialog's "IN TRANSIT" cover, the faction's <faction>_load.dds over the window fading
--     out from 1.5 s to 3.5 s; the remastered picture is that cover's texture.
-- Both are laid as a COVER: scaled to fill the window with their shape kept, centred, what lies outside the window cut
-- off (the art keeps what matters off its outer 12 percent, so 21:9, 16:10, 4:3 and 5:4 lose nothing of it). The
-- original's pictures stay stretched, as the original has them. The cut is made by the texels shown (Bitmap SetUV,
-- whole texels; a film's the same by the Movie's SetUV, ours: maui/simple_controls.cpp), the bitmap or the film itself
-- the window's size: so the graphics card still draws it over the whole window (maui/control.cpp OfferToCard: a
-- picture that covers exactly the window). What was shown, for the tests: RemasterLoadScreen.loading (the file shown
-- during the load: the remastered film's, the remastered still's, or "film": the original's), .under (the remastered
-- still laid under a remastered film until its first picture, or false), .stillLeft (false; once the still under a
-- film is taken away: the pictures the film had turned into pixels by then, 1 or more), .transit (the cover's file, or
-- "original"), .cover (texels: the texels shown { x0, y0, x1, y1 }; window: the window's size { w, h }; at the last
-- layout of a remastered picture or film).
RemasterLoadScreen = { loading = false, under = false, stillLeft = false, transit = false, cover = false }
-- The cover itself (the remastered one, while it is there; false with the original's): a loaded game's views wait for
-- it to begin fading (/moho64ui/lua/savedgame.lua, HoldViewsUnderCover).
RemasterCoverControl = false

-- The remastered file for the profile's loading faction with the extension `ext` ('.dds' the still, '.sfd' the film),
-- or false: the option says Original, or there is no such file for that faction.
local function RemasterLoadingFile(ext)
    if Prefs.GetOption('remaster_loading_screens') == 'original' then return false end
    local factions = import("/lua/factions.lua").Factions
    local pref = Prefs.GetFromCurrentProfile('LoadingFaction')
    local texture = factions[pref] and factions[pref].loadingTexture or '/UEF_load.dds'
    local name = string.lower(string.gsub(texture, '^.*/', ''))
    local path = '/remaster_ui/loading/' .. string.gsub(name, '%.dds$', '') .. ext
    if DiskGetFileInfo(path) then return path end
    return false
end

-- The remastered picture for the profile's loading faction (as FAF's LoadDialog and StopLoadingDialog choose it), or
-- false: the option says Original, or there is no remastered file for that faction.
function RemasterLoadingPicture()
    return RemasterLoadingFile('.dds')
end

-- The remastered film for the profile's loading faction (the still's name with .sfd for .dds), or false: the option
-- says Original, or there is no remastered film for that faction.
function RemasterLoadingFilm()
    return RemasterLoadingFile('.sfd')
end

-- The size of what a cover is laid on: a bitmap's texture, or a film's picture.
local function RemasterSourceSize(control)
    if control.MovieWidth then return control.MovieWidth(), control.MovieHeight() end
    return control.BitmapWidth(), control.BitmapHeight()
end

-- The texels of a texW x texH picture shown to cover a winW x winH window: the window's shape, as large as the picture
-- holds, centred (whole texels).
function RemasterCoverTexels(texW, texH, winW, winH)
    if texW <= 0 or texH <= 0 or winW <= 0 or winH <= 0 then return 0, 0, texW, texH end
    local w, h = texW, texH
    if texW * winH > texH * winW then
        w = math.floor(texH * winW / winH + 0.5)  -- (a narrower window: the sides cut off)
    else
        h = math.floor(texW * winH / winW + 0.5)  -- (a taller one: the top and the bottom)
    end
    local x0, y0 = math.floor((texW - w) / 2), math.floor((texH - h) / 2)
    return x0, y0, x0 + w, y0 + h
end

-- The lowest point of the emblem of a remastered picture laid as a cover on `bitmap`, in the window's pixels (the art's
-- composition, the visuals track's, 2026-12-04: the emblem centred at x 1920, y 1048 of 3840 x 2160, its ring's ticks to
-- radius 389; Seraphim's has no ring, its heart smaller, inside that). From the bitmap's place and the cover's rule, so
-- that a line laid by it follows a new window size at once. A remastered film (`bitmap` the Movie) is taken to have
-- the still's composition at its own size (cybran_load.sfd: 2560 x 1440, the same 16:9).
function RemasterEmblemBottom(bitmap)
    local tw, th = RemasterSourceSize(bitmap)
    local top, w, h = bitmap.Top(), bitmap.Right() - bitmap.Left(), bitmap.Bottom() - bitmap.Top()
    local _, y0, _, y1 = RemasterCoverTexels(tw, th, w, h)
    if y1 <= y0 or th <= 0 then return top end
    return top + ((1048 + 389) * th / 2160 - y0) * h / (y1 - y0)
end

-- The text lines below `root` (not `root` itself), in the order they were made: FAF's own on its two screens (the
-- loading screen's IN TRANSIT line, then its tip line when the tips are on; the cover's IN TRANSIT line).
local function RemasterTextsIn(root)
    local found = {}
    root:ApplyFunction(function(c)
        if c ~= root and c.GetText and c.SetText then table.insert(found, c) end
    end)
    return found
end

-- FAF's ":: IN TRANSIT ::" line over a remastered picture (`bitmap`, laid as a cover over `parent`, the window): FAF lays
-- it 200 below the window's middle (AtCenterIn, scaled by the interface's scale), which a remastered emblem can reach
-- (21:9, 16:10, 4K at scale 1). It goes 10 pixels under the emblem's lowest point where that is lower than FAF's place;
-- what hangs under it (`below()`: pixels: FAF's tip line, laid 40 under it by FAF, and our two lines) is kept inside the
-- window, 8 pixels from its bottom: where the window is too short for both, the lines go as low as fits (on the emblem
-- then). The original's pictures keep FAF's place. Its tip follows it (FAF's CenteredBelow).
local function RemasterPlaceUnderEmblem(line, bitmap, parent, below)
    line.Top:Set(function()
        local scale = LayoutHelpers.GetPixelScaleFactor()
        local top = math.floor(parent.Top() + (parent.Height() - line.Height()) * 0.5 + 200 * scale)
        top = math.max(top, math.ceil(RemasterEmblemBottom(bitmap) + 10))
        return math.min(top, math.floor(parent.Bottom() - 8 - line.Height() - below()))
    end)
end

-- The cover laid on `bitmap` (made with border 0 and filling the window; or a remastered film, a Movie filling it) for
-- the window's size now; again only when that size changed. `under`: the still under a film, not what the tests read
-- (RemasterLoadScreen.cover stays the film's).
local function RemasterCover(bitmap, under)
    -- (its place's own size: FillParent sets its edges; its Width and Height stay the texture's)
    local tw, th = RemasterSourceSize(bitmap)
    local ww, wh = bitmap.Right() - bitmap.Left(), bitmap.Bottom() - bitmap.Top()
    local size = tw .. 'x' .. th .. ' ' .. ww .. 'x' .. wh
    if bitmap.remasterCoverFor == size then return end
    bitmap.remasterCoverFor = size
    local x0, y0, x1, y1 = RemasterCoverTexels(tw, th, ww, wh)
    bitmap:SetUV(x0 / tw, y0 / th, x1 / tw, y1 / th)
    if not under then RemasterLoadScreen.cover = { texels = { x0, y0, x1, y1 }, window = { ww, wh } } end
end

do
    local RemasterGameLoadDialog = LoadDialog
    LoadDialog = function(parent)
        -- (the remastered film or still in the original film's place: the game's own screen made with our maker for its
        -- `Movie`, a local of this chunk, for that one call. A remastered film is the game's own Movie of our file, which
        -- the screen loops and plays as its own; the still takes the film's calls, Loop and Play, as nothing.)
        local picture, filmFile = RemasterLoadingPicture(), RemasterLoadingFilm()
        local shows, under = "film", false
        RemasterLoadScreen.under, RemasterLoadScreen.stillLeft = false, false
        local movie
        if picture or filmFile then
            local film = Movie
            Movie = function(at, file)
                if filmFile then
                    local made = film(at, filmFile)
                    if made:IsLoaded() then
                        shows = filmFile
                        -- (the still under it, a child drawn below it (a lower Depth; gone with it), until the film has
                        -- a picture: the film's first is decoded as it opens, so in the film's first frame step; then
                        -- taken away, so that only one picture over the whole window is drawn)
                        if picture then
                            under = Bitmap(made)
                            under:SetTexture(picture, 0)
                            LayoutHelpers.FillParent(under, made)
                            under.Depth:Set(function() return made.Depth() - 0.5 end)
                            under:SetNeedsFrameUpdate(true)
                            under.OnFrame = function(self, delta) RemasterCover(self, true) end
                            RemasterLoadScreen.under = picture
                        end
                        made.OnFrame = function(self, delta)
                            RemasterCover(self)
                            if under then
                                local has, converted = moho64ui_MovieShown(self)
                                if has then
                                    if not IsDestroyed(under) then under:Destroy() end
                                    under = false
                                    -- (the still is the cover after the load too, below: read and decoded ahead on
                                    -- another thread while the film plays. Never drawn under a film that has its
                                    -- picture at once, it was first read in the game's first frame: 70-75 ms of it)
                                    if rawget(_G, 'moho64ui_PrefetchTextures') then moho64ui_PrefetchTextures({ picture }) end
                                    RemasterLoadScreen.stillLeft = math.max(converted, 1)
                                end
                            end
                        end
                        return made
                    end
                    -- (a film that does not open: the still, else the original's film)
                    WARN("moho64ui: the remastered loading film " .. filmFile .. " does not open: " .. (picture and "the still instead" or "the original's film"))
                    made:Destroy()
                    if not picture then return film(at, file) end
                end
                shows = picture
                local still = Bitmap(at)
                still:SetTexture(picture, 0)
                still.Loop = function(self, loop) end
                still.Play = function(self) end
                still:SetNeedsFrameUpdate(true)
                still.OnFrame = function(self, delta) RemasterCover(self) end
                return still
            end
            local made, why = pcall(RemasterGameLoadDialog, parent)
            Movie = film
            if not made then error(why, 0) end
            movie = why
            if shows ~= "film" then
                -- (laid out by the screen now: the cover from its first frame, the still's under a film too)
                if under then RemasterCover(under, true) end
                RemasterCover(movie)
            end
        else
            movie = RemasterGameLoadDialog(parent)
        end
        RemasterLoadScreen.loading = shows
        local remastered = shows ~= "film"  -- (the lines laid under the emblem: over a remastered film or still)
        LOG("moho64ui: the loading screen shows " .. (shows ~= "film" and shows or "the faction's film (the original's)") ..
            (RemasterLoadScreen.under and (", over " .. RemasterLoadScreen.under .. " until its first picture") or ""))
        RemasterLoadLine.text, RemasterLoadLine.looks, RemasterLoadLine.step, RemasterLoadLine.stepSeen = "", 0, "", {}
        -- (a line of the two, placed as the screen's own: its ":: IN TRANSIT ::" is 200 below the middle and its tip,
        -- one line, 40 under that; ours come under the tip)
        -- Over a remastered picture the screen's lines never lie on its emblem: FAF's IN TRANSIT goes under it where it
        -- reaches lower (RemasterPlaceUnderEmblem), its tip follows, and ours keep under FAF's lowest line (14 under it,
        -- the second 26 under the first: their places under FAF's own as the screen has them at 1920 x 1080), never
        -- above their own places unless those lie outside the window. Room for ours is kept under FAF's (60 at scale 1)
        -- even before they are made.
        local fafLines = remastered and RemasterTextsIn(movie) or {}
        local inTransit, tip = fafLines[1], fafLines[2]
        if inTransit then
            RemasterPlaceUnderEmblem(inTransit, movie, parent, function()
                local scale = LayoutHelpers.GetPixelScaleFactor()
                return (tip and (40 * scale + tip.Height()) or 0) + 60 * scale
            end)
        end
        local lowest = tip or inTransit
        local function Line(below)
            local line = UIUtil.CreateText(movie, "", 16, UIUtil.bodyFont)
            line:SetColor('FFA0A8B0')
            line:SetDropShadow(true)
            LayoutHelpers.AtCenterIn(line, parent, below)
            if lowest then
                line.Top:Set(function()
                    local scale = LayoutHelpers.GetPixelScaleFactor()
                    local top = math.floor(parent.Top() + (parent.Height() - line.Height()) * 0.5 + below * scale)
                    local under = math.floor(lowest.Bottom() + (14 + below - 300) * scale)
                    -- (and inside the window: their own place too low for it gives way, never above FAF's lines)
                    local fits = math.floor(parent.Bottom() - 8 - line.Height() - (326 - below) * scale)
                    return math.max(under, math.min(math.max(top, under), fits))
                end)
            end
            return line
        end
        RemasterLoadLine.lay = Line  -- (for the tests: a line laid as this screen lays its own; ui/tests/loadscreen.lua)
        ForkThread(function()
            local began = moho64ui_WallSeconds()
            local first = rawget(_G, 'moho64ui_ShaderWork') and moho64ui_ShaderWork()
            local before = first and first.compiled or 0
            local line, stepLine = false, false
            local lastLook, lastStep = false, 0
            -- (the step looked at ten times a second; the graphics at once, then once a second: a compile at work is
            -- said from the screen's first frames)
            while WorldIsLoading() and not IsDestroyed(movie) do
                local step = rawget(_G, 'moho64ui_LoadStep') and moho64ui_LoadStep() or 0
                if step ~= lastStep then
                    lastStep = step
                    local text = RemasterLoadStepText(step)
                    if text ~= "" then
                        if not stepLine then stepLine = Line(300) end
                        stepLine:SetText(text)
                        RemasterLoadLine.step = text
                        -- (into the log with the load's seconds: a report shows which step a long load stood in)
                        LOG(string.format("moho64ui: the loading screen says: %s (%.1f s into the load)", text, moho64ui_WallSeconds() - began))
                        table.insert(RemasterLoadLine.stepSeen, step)
                    end
                end
                local now = moho64ui_WallSeconds()
                if not lastLook or now - lastLook >= 1 then
                    lastLook = now
                    local work = rawget(_G, 'moho64ui_ShaderWork') and moho64ui_ShaderWork()
                    local text = RemasterLoadLineText(work, before, now - began)
                    before = work and work.compiled or before
                    RemasterLoadLine.looks = RemasterLoadLine.looks + 1
                    if text ~= "" then
                        if not line then line = Line(326) end
                        line:SetText(text)
                        -- (into the log once a kind: a report then shows that the load was long and why)
                        if string.sub(text, 1, 30) ~= string.sub(RemasterLoadLine.text, 1, 30) then
                            LOG("moho64ui: the loading screen says: " .. text)
                        end
                        RemasterLoadLine.text = text
                    end
                end
                WaitSeconds(0.1)
            end
        end)
        return movie
    end
end

-- FA Remastered: the "IN TRANSIT" cover after the load with the remastered picture (RemasterLoadScreen above): the
-- game's own StopLoadingDialog, its one Bitmap (the cover; `Bitmap` a local of this chunk, ours for that one call)
-- given the remastered texture, then laid as a cover, again whenever the window's size changes while it fades (its
-- fade, the game's OnFrame, goes on as it was).
do
    local RemasterGameCreateWldUIProvider = CreateWldUIProvider
    function CreateWldUIProvider()
        RemasterGameCreateWldUIProvider()
        -- (graphics built into the processor: a first start's Low is there before any game, however it was begun, makes its
        -- first picture: this is the loading screen's first call, before the map is opened)
        local start = provider.StartLoadingDialog
        provider.StartLoadingDialog = function(self)
            local low, why = pcall(function() import("/moho64ui/lua/firstadvice.lua").StartLow() end)
            if not low then WARN("FA Remastered: the first start's settings: " .. tostring(why)) end
            return start(self)
        end
        local stop = provider.StopLoadingDialog
        provider.StopLoadingDialog = function(self)
            local picture = RemasterLoadingPicture()
            RemasterCoverControl = false
            if not picture then
                RemasterLoadScreen.transit = "original"
                return stop(self)
            end
            local bitmap, cover = Bitmap, false
            Bitmap = function(parent, file, name)
                local made = bitmap(parent, file, name)
                if not cover then
                    cover = made
                    made:SetTexture(picture, 0)
                end
                return made
            end
            local done, why = pcall(stop, self)
            Bitmap = bitmap
            if not done then error(why, 0) end
            RemasterLoadScreen.transit = picture
            RemasterCoverControl = cover
            if cover and not IsDestroyed(cover) then
                RemasterCover(cover)
                -- (its IN TRANSIT line under the emblem, as on the loading screen; nothing hangs under it here)
                local inTransit = RemasterTextsIn(cover)[1]
                if inTransit then RemasterPlaceUnderEmblem(inTransit, cover, GetFrame(0), function() return 0 end) end
                local fade = cover.OnFrame
                cover.OnFrame = function(this, delta)
                    RemasterCover(this)
                    if fade then fade(this, delta) end
                end
            end
        end
    end
end
