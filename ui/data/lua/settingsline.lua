-- FA Remastered: the line shown while changed graphics settings are made ready in a match (2027-01-01; the renderer's
-- WorldPicture::HoldForSettings). What the new settings need for the first time can take seconds, on an older card much
-- longer; the last picture stays on the window meanwhile, and the game and this interface go on. The line says so, from
-- 0.3 s on (a change that is ready sooner shows nothing) and fading in, and goes with the hold. It lies over the open
-- Options and takes no click.
local UIUtil = import('/lua/ui/uiutil.lua')
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local Group = import('/lua/maui/group.lua').Group

local kFrom, kFade = 0.3, 0.3  -- (seconds)
local my = { ticker = false, panel = false }

-- What is shown, for the tests: text, second ("" when none), alpha, shown (how often a line was made).
State = { text = "", second = "", alpha = 0, shown = 0 }

-- The seconds the picture has been held, 0 when it is not (a program of before has no such function).
function Held()
    local held = rawget(_G, 'moho64ui_SettingsHeld')
    return held and held() or 0
end

local function Hide()
    if my.panel then my.panel:Destroy() end
    my.panel = false
    State.text, State.second, State.alpha = "", "", 0
end

local function Show()
    local root = GetFrame(0)
    local panel = Bitmap(root)
    panel:SetSolidColor('c0060c10')
    panel:DisableHitTest()
    panel.Depth:Set(root:GetTopmostDepth() + 10)
    local text = UIUtil.CreateText(panel, LOC("Preparing the new graphics settings"), 18, UIUtil.bodyFont)
    local second = UIUtil.CreateText(panel, LOC("The picture stands still meanwhile, the game goes on"), 13, UIUtil.bodyFont)
    text:SetColor('ffffffff')
    second:SetColor('ffb8c4cc')
    for _, line in { text, second } do
        line:SetDropShadow(true)
        line:DisableHitTest()
        LayoutHelpers.DepthOverParent(line, panel, 1)
        LayoutHelpers.AtHorizontalCenterIn(line, panel)
    end
    LayoutHelpers.AtTopIn(text, panel, 8)
    LayoutHelpers.Below(second, text, 3)
    LayoutHelpers.AtHorizontalCenterIn(second, panel)
    panel.Width:Set(function() return math.max(text.Width(), second.Width()) + LayoutHelpers.ScaleNumber(36) end)
    LayoutHelpers.SetHeight(panel, 54)
    LayoutHelpers.AtHorizontalCenterIn(panel, root)
    LayoutHelpers.AtTopIn(panel, root, 110)
    my.panel, panel.text, panel.second = panel, text, second
    State.shown = State.shown + 1
end

function Frame()
    local held = Held()
    if held <= kFrom then
        if my.panel then Hide() end
        return
    end
    if not my.panel then Show() end
    local alpha = math.min((held - kFrom) / kFade, 1)
    if alpha ~= State.alpha then my.panel:SetAlpha(alpha, true) end
    State.alpha, State.text = alpha, my.panel.text:GetText()
    -- (the second line only while the game does go on)
    local goesOn = not SessionIsPaused()
    if goesOn == my.panel.second:IsHidden() then my.panel.second:SetHidden(not goesOn) end
    State.second = goesOn and my.panel.second:GetText() or ""
end

-- Made with each new game screen.
function Create()
    if my.ticker then my.ticker:Destroy() end
    Hide()
    local root = GetFrame(0)
    my.ticker = Group(root, "settingsLineTicker")
    LayoutHelpers.SetDimensions(my.ticker, 1, 1)
    LayoutHelpers.AtLeftTopIn(my.ticker, root, 0, 0)
    my.ticker:DisableHitTest()
    my.ticker:SetNeedsFrameUpdate(true)
    my.ticker.OnFrame = function(self, delta) Frame() end
end
