-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A box in the middle of the screen over a darkened game: `Popup(parent, content)`, as large as the content. It closes
-- by Close(), by Escape (OnEscapePressed) and by a click beside it; OnClosed is told, whichever way it went.
local UIUtil = import('/lua/ui/uiutil.lua')
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Group = import('/lua/maui/group.lua').Group
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local Escape = import('/lua/ui/dialogs/eschandler.lua')

Popup = Class(Group) {
    __init = function(self, parent, content)
        Group.__init(self, parent, 'plainPopup')
        LayoutHelpers.FillParent(self, parent)
        self.Depth:Set(GetFrame(parent:GetRootFrame():GetTargetHead()):GetTopmostDepth() + 1)

        local shade = Bitmap(self)
        shade:SetSolidColor('80000000')
        LayoutHelpers.FillParent(shade, self)
        shade.HandleEvent = function(control, event)
            if event.Type == 'ButtonPress' then self:Close() end
            return true
        end

        -- (a click on the box itself is not one beside it)
        local face = Bitmap(self)
        face:SetSolidColor('00000000')
        LayoutHelpers.FillParent(face, content)
        face.Depth:Set(function() return self.Depth() + 3 end)
        face.HandleEvent = function() return true end

        local background = UIUtil.CreateNinePatchStd(self, '')
        LayoutHelpers.FillParentFixedBorder(background, content, 64)
        background.Depth:Set(function() return self.Depth() + 2 end)

        content:SetParent(self)
        LayoutHelpers.AtCenterIn(content, self)
        content.Depth:Set(function() return self.Depth() + 4 end)

        self.escapeTaken = false
        Escape.PushEscapeHandler(function()
            Escape.PopEscapeHandler()
            self.escapeTaken = true
            self:OnEscapePressed()
        end)
    end,

    Close = function(self)
        if self.closing then return end
        self.closing = true
        self:OnClosed()
        self:Destroy()
    end,

    OnEscapePressed = function(self)
        self:Close()
    end,

    OnClosed = function(self)
        if not self.escapeTaken then Escape.PopEscapeHandler() end
    end,
}
