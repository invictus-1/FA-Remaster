-- FA Remastered: the campaign is played the original game's way, from the Campaign menu (Chris,
-- 2026-10-16). FAF's briefing makes its Launch button and switches it off at once (FAF plays the
-- campaign through its co-op lobby); here it works again: the button is caught as the briefing
-- makes it and switched on after. And two of FAF's callers still call the briefing the original's
-- way, with an operation's ID and its data (campaignmanager.LaunchBriefing, the next operation's
-- briefing after a won one; selectcampaign's TimelineFMV, the first operation's after the first
-- visit's film), which FAF's CreateUI(parent, scenarioPath) cannot take: such a call opens that
-- operation's scenario. (This program's own code, a hook: the game's files stay as they are.
-- Listed as a deviation from FAF in ui/README.md.)
-- Without FAF the briefing is the original's, called with an operation's ID and its data: passed on as they are.
local FAFCreateUI = CreateUI
local plain = not DiskGetFileInfo('/lua/version.lua')
function CreateUI(parent, scenarioPath)
    if type(parent) == 'string' and not plain then
        scenarioPath = '/maps/' .. parent .. '/' .. parent .. '_scenario.lua'
        parent = nil
    end
    -- FAF's briefing takes its title from opName, which only FAF's co-op maps have: the stock operations'
    -- long_name, as the original's briefing showed it (else the title reads "[no text]")
    local opFile = scenarioPath and not plain and string.gsub(scenarioPath, '_scenario.lua', '_operation.lua')
    if opFile and DiskGetFileInfo(opFile) then
        local opData = import(opFile).operationData
        if opData and not opData.opName then
            opData.opName = opData.long_name or opData.name
        end
    end
    local UIUtil = import("/lua/ui/uiutil.lua")
    local makeButton = UIUtil.CreateButtonStd
    local launch = nil
    UIUtil.CreateButtonStd = function(buttonParent, filename, label, a, b, c, d, e, f)
        local button = makeButton(buttonParent, filename, label, a, b, c, d, e, f)
        if label == "<LOC opbrief_0003>Launch" then
            launch = button
        end
        return button
    end
    local ok, result = pcall(FAFCreateUI, parent, scenarioPath)
    UIUtil.CreateButtonStd = makeButton
    if not ok then
        error(result, 0)
    end
    if launch then
        launch:Enable()
        -- (day, night and weather, as a skirmish has them: Chris, 2026-12-07; FAF's co-op lobby has its own options)
        import('/moho64ui/lua/campaignsky.lua').CreatePanel(launch:GetParent())
    end
    return result
end

-- The briefing's film stopped by its button: the other buttons go on first, so that Restart has its voice again and the
-- button its picture, and no voice stays stopped behind the briefing (Skip, Back, Escape, Launch). (The original's own fault, in FAF's briefing too.)
do
    local held = false
    function PauseVoice(category, pause)  -- (this file's calls only)
        held = pause
        return _G.PauseVoice(category, pause)
    end
    local gameCreate = CreateUI
    function CreateUI(...)
        held = false
        local buttons, gameButton = {}, UIUtil.CreateButtonStd
        UIUtil.CreateButtonStd = function(...)
            local button = gameButton(unpack(arg))
            table.insert(buttons, {file = arg[2], button = button})
            return button
        end
        local ok, result = pcall(gameCreate, unpack(arg))
        UIUtil.CreateButtonStd = gameButton
        if not ok then error(result, 0) end
        local play = false
        for _, one in buttons do
            if one.file == '/dialogs/movie-control/nav-pause' then play = one.button end
        end
        for _, one in buttons do
            local button = one.button
            if play and button ~= play and button.OnClick then
                local gameClick = button.OnClick
                button.OnClick = function(...)
                    if held then play.OnClick(play) end
                    return gameClick(unpack(arg))
                end
            end
        end
        return result
    end
end
