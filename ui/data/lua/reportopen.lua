-- FA Remastered: "Open a Report" (ours, not the game's; the debugger's step C, second half, Chris 2026-11-28). A report
-- by hand ("Report a Problem", /moho64ui/lua/report.lua) is a zip on the Desktop that holds the game's record up to the
-- moment the player asked, and the game's time of that asking in its note. The main menu's line "Open a Report" lists
-- the reports that lie on the Desktop, newest first, each with its note; the one picked has its record taken out of
-- the zip and played as a replay the way the game's Replay dialog plays one, and once it runs the replay goes to 30
-- seconds before the asking by the replay timeline's own jump and pauses there (from there on the timeline and the
-- replay's step, remaster_step, look at what the player saw). A report made outside a game holds no record: it is
-- listed, says "no game in it", and cannot be opened.
-- The host keeps the place: moho64ui_ReportFile (ui/user/report.cpp) lists and opens only zips of that name in the
-- Desktop folder, takes the record into this program's own folder (<preferences>/reports/opened) and keeps which
-- report was opened, for the replay's interface to find once ("opened": a new Lua state after the launch).
local UIUtil = import("/lua/ui/uiutil.lua")

-- How things stand, for the tests: files (the list shown last), box (the box up now), last (the record extracted last,
-- or false), why (why none, or why it did not start), launched (the replay's start was asked and taken), opened (in the
-- replay: what the host said of it), arrived ({ tick, target, asked } once the replay stands where it should).
State = { files = false, last = false, why = false, launched = false, opened = false, arrived = false }
Controls = { box = false }

-- seconds as "m:ss"
function TimeText(seconds)
    local s = math.floor(seconds or 0)
    return string.format("%d:%02d", math.floor(s / 60), math.mod(s, 60))
end

-- A row's text: "name (date) - the note"; a report without a game says so. Long notes are cut to keep the box's width
-- (700, about 105 letters: 58 are the name and the date, 16 "no game in it").
function RowText(file)
    local text = file.name .. " (" .. tostring(file.when) .. ")"
    local note = file.note or ""
    local most = file.replay and 44 or 28
    if string.len(note) > most then note = string.sub(note, 1, most - 3) .. "..." end
    if note ~= "" then text = text .. " - " .. note end
    if not file.replay then text = text .. " - " .. LOC("no game in it") end
    return text
end

-- A box of the game's own parts, as the settings file's (/moho64ui/lua/settingsfile.lua Box): `head`, then `name` in
-- white, then the rows (each { text, onClick }: a row without onClick is shown greyer and does nothing), then `rest`
-- wrapped. Enter, Escape, the button or a click beside it closes it; a click on a row closes it first.
local function Box(head, name, rest, rows)
    if Controls.box and not IsDestroyed(Controls.box) then Controls.box:Close() end
    local Popup = import("/lua/ui/controls/popups/popup.lua").Popup
    local Group = import("/lua/maui/group.lua").Group
    local LayoutHelpers = import("/lua/maui/layouthelpers.lua")
    local parent = GetFrame(0)
    local content = Group(parent)
    local probe = UIUtil.CreateText(content, "", 14, UIUtil.bodyFont)
    probe:Hide()
    local wrapped = import("/lua/maui/text.lua").WrapText(rest or "", LayoutHelpers.ScaleNumber(640),
        function(t) return probe:GetStringAdvance(t) end)
    local lines = { { text = head, size = 16, colour = UIUtil.fontColor } }
    if name and name ~= "" then table.insert(lines, { text = name, size = 16, colour = 'FFFFFFFF' }) end
    for _, row in rows or {} do
        table.insert(lines, { text = row.text, size = 14, colour = row.onClick and 'FFA0A8B0' or 'FF687078', onClick = row.onClick, row = true })
    end
    table.insert(lines, { text = "", size = 8 })
    for _, line in wrapped do table.insert(lines, { text = line, size = 14, colour = 'FFA0A8B0' }) end
    LayoutHelpers.SetDimensions(content, 700, 84 + 22 * table.getn(lines))
    local box
    local above, texts, links, rowTexts = false, {}, {}, {}
    for _, line in lines do
        local t = UIUtil.CreateText(content, line.text, line.size, UIUtil.bodyFont)
        if line.colour then t:SetColor(line.colour) end
        if above then LayoutHelpers.Below(t, above, 4) else LayoutHelpers.AtTopIn(t, content, 14) end
        LayoutHelpers.AtHorizontalCenterIn(t, content)
        if line.onClick then
            local onClick, colour = line.onClick, line.colour
            t:EnableHitTest()
            t.HandleEvent = function(self, event)
                if event.Type == 'MouseEnter' then
                    self:SetColor('FFFFFFFF')
                elseif event.Type == 'MouseExit' then
                    self:SetColor(colour)
                elseif event.Type == 'ButtonPress' then
                    box:Close()
                    onClick()
                    return true
                end
                return false
            end
            table.insert(links, t)
        end
        if line.row then table.insert(rowTexts, t) end
        above = t
        table.insert(texts, t)
    end
    local ok = UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/medium/', rows and "<LOC _Cancel>Cancel" or "<LOC _Ok>Ok")
    LayoutHelpers.AtHorizontalCenterIn(ok, content)
    LayoutHelpers.AtBottomIn(ok, content, 10)
    box = Popup(parent, content)
    box.texts, box.links, box.rows, box.content = texts, links, rowTexts, content
    -- (Escape: in a game the popup's own handler, which the game's popup takes off the stack twice; on the main menu
    -- the menu's handler goes first, so the box names its own: ui/data/hook/lua/ui/uimain.lua)
    local escaped = false
    box.OnEscapePressed = function(self)
        escaped = true
        self:Close()
    end
    local uimain = import("/lua/ui/uimain.lua")
    local function OnEscape() box:Close() end
    uimain.RemasterEscapePush(OnEscape)
    box.OnClosed = function(self)
        uimain.RemasterEscapeDrop(OnEscape)
        if not escaped then import("/lua/ui/dialogs/eschandler.lua").PopEscapeHandler() end
        if Controls.box == self then Controls.box = false end
    end
    ok.OnClick = function() box:Close() end
    UIUtil.MakeInputModal(box, function() box:Close() end, function() box:Close() end)
    Controls.box = box
    return box
end

-- The report `name` of the Desktop opened: its record taken out and played as a replay, as the game's Replay dialog
-- does (FAF's replay.lua DoReplayLaunch: LaunchReplaySession, the file kept as the front end's 'replay_filename', the
-- menu's group destroyed, MenuCommon.MenuCleanup). `menu`: the main menu's group (none: the menu stays as it is). A box
-- says why when it cannot. Returns true when the replay starts.
function Open(name, menu)
    local file, why = moho64ui_ReportFile("open", name)
    State.last, State.why, State.launched = file or false, why or false, false
    if not file then
        LOG("moho64ui: a report not opened: " .. tostring(name) .. " (" .. tostring(why) .. ")")
        Box(LOC("The report could not be opened:"), name, tostring(why))
        return false
    end
    if not LaunchReplaySession(file) then
        State.why = "the replay did not start"
        local other = import("/moho64ui/lua/otherfiles.lua").Reason()
        if other then
            Box(LOC("The report's game could not be started:"), name, other)
            return false
        end
        Box(LOC("The report's game could not be started:"), name,
            LOC("Its record was taken out of the report, but the game would not play it (the log says why). The game may need a map or a mod that is not installed here."))
        return false
    end
    State.launched = true
    SetFrontEndData('replay_filename', file)
    if menu and not IsDestroyed(menu) then menu:Destroy() end
    import("/lua/ui/menus/menucommon.lua").MenuCleanup()
    return true
end

-- The reports on the Desktop, newest first, to pick one from; none: a box that says what a report is.
function Choose(menu)
    local files, place = moho64ui_ReportFile("list")  -- (place: the folder looked in where the system names no Desktop)
    files = files or {}
    State.files = files
    if table.getn(files) == 0 then
        return Box(place and string.format(LOC("No report was found in %s."), place) or LOC("No report was found on your Desktop."), "",
            place and LOC("A report is the file remaster_report_<date>_<time>.zip that Report a Problem writes into that folder. Put one there to open it.")
                or LOC("A report is the file remaster_report_<date>_<time>.zip that Report a Problem writes onto the Desktop. Put one there to open it."))
    end
    local rows = {}
    for i, file in files do
        if i > 10 then break end
        local name = file.name
        table.insert(rows, { text = RowText(file), onClick = file.replay and function() Open(name, menu) end or nil })
    end
    return Box(place and string.format(LOC("Open a report from %s:"), place) or LOC("Open a report from your Desktop:"), "", LOC("Click a report to watch its game: it starts 30 seconds before the moment the problem was reported, paused there."), rows)
end

-- In a replay's first frame (ui/data/hook/lua/ui/game/gamemain.lua): when this replay is the report opened last, it
-- pauses, goes to 30 seconds before the asking (0 if that is earlier) by the timeline's own jump (/moho64ui/lua/timeline.lua
-- Seek: its bar shows the jump's progress), stays paused there, and the log says where. A report without a time of the
-- asking plays from the start as any replay. Returns whether this replay is an opened report.
function OnReplayStart()
    local opened = rawget(_G, 'moho64ui_ReportFile') and moho64ui_ReportFile("opened")
    if not opened then return false end
    State.opened, State.arrived = opened, false
    if not opened.asked then
        LOG("moho64ui: a report opened: " .. opened.name .. ", at 0:00 (no time of the asking in it)")
        State.arrived = { tick = GameTick(), target = 0 }
        return true
    end
    ForkThread(function()
        local target = math.max(0, math.floor(opened.asked) * 10 - 300)
        SessionRequestPause()
        local Timeline = import("/moho64ui/lua/timeline.lua")
        if target > GameTick() then
            local ok, why = Timeline.Seek(target)
            if not ok then WARN("moho64ui: a report opened: the jump to beat " .. target .. " was not made: " .. tostring(why)) end
        end
        -- (the jump's end: the host's seek over and the tick standing still, the replay held)
        local still, last = 0, -1
        for i = 1, 36000 do
            WaitFrames(1)
            local s = moho64ui_ReplayTimeline()
            local now = GameTick()
            if s and not s.seeking and SessionIsPaused() and now == last then still = still + 1 else still = 0 end
            last = now
            if still >= 5 then break end
        end
        local at = GameTick()
        State.arrived = { tick = at, target = target, asked = opened.asked }
        LOG("moho64ui: a report opened: " .. opened.name .. ", at " .. TimeText(at / 10) .. " (the player asked at " .. TimeText(opened.asked) .. ")")
    end)
    return true
end
