-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Popup(parent, content): the box our own windows stand in, in the middle of the screen, the game behind it dimmed. It
-- closes by Close(), by Escape and by a click beside it. A window may put its own functions in place of two of its:
-- OnEscapePressed (asked by Escape; it closes the box unless the window says otherwise) and OnClosed (told once, just
-- before the box goes). Three layers, from the back: the dimming, the panel, the content.
local UIUtil = import('/lua/ui/uiutil.lua')
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Group = import('/lua/maui/group.lua').Group
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local Escape = import('/lua/ui/dialogs/eschandler.lua')

-- A plain-coloured layer of the box, `step` layers above its back, that answers a click with `onClick`.
local function Layer(box, over, colour, step, onClick)
    local layer = Bitmap(box)
    layer:SetSolidColor(colour)
    LayoutHelpers.FillParent(layer, over)
    layer.Depth:Set(function() return box.Depth() + step end)
    layer.HandleEvent = function(_, event)
        if onClick and event.Type == 'ButtonPress' then onClick() end
        return true
    end
    return layer
end

Popup = Class(Group) {
    __init = function(self, parent, content)
        Group.__init(self, parent, 'plainPopup')
        local screen = parent:GetRootFrame()
        LayoutHelpers.FillParent(self, screen)
        self.Depth:Set(screen:GetTopmostDepth() + 1)

        Layer(self, self, '80000000', 1, function() self:Close() end)
        local panel = UIUtil.CreatePlainPanel(self, content)
        panel.Depth:Set(function() return self.Depth() + 2 end)
        Layer(self, content, '00000000', 4)  -- (a click on the box itself is not one beside it)

        content:SetParent(self)
        content.Depth:Set(function() return self.Depth() + 5 end)
        LayoutHelpers.AtCenterIn(content, self)

        self.escape = Escape.TakeNextEscape(function() self:OnEscapePressed() end)
    end,

    OnEscapePressed = function(self)
        self:Close()
    end,

    OnClosed = function(self)
    end,

    -- (gone without Close(), its parent taken down: Escape is not its any more)
    OnDestroy = function(self)
        Escape.LeaveEscape(self.escape)
    end,

    Close = function(self)
        if self.gone then return end
        self.gone = true
        self:OnClosed()
        self:Destroy()
    end,
}
