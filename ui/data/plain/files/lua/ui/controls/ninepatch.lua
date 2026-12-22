-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A frame of eight pictures round a rectangle, and one for its middle (false: none): the control's own edges are the
-- middle's, the frame lies outside them.
local Group = import('/lua/maui/group.lua').Group
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap

NinePatch = Class(Group) {
    __init = function(self, parent, middle, upperLeft, upperRight, lowerLeft, lowerRight, left, right, upper, lower)
        Group.__init(self, parent, 'ninePatch')
        -- side: -1 before the middle's edge, 1 after it, 0 along the whole of it
        local function piece(picture, across, down)
            local b = Bitmap(self, picture)
            if across < 0 then b.Right:Set(self.Left) elseif across > 0 then b.Left:Set(self.Right)
            else b.Left:Set(self.Left) b.Right:Set(self.Right) end
            if down < 0 then b.Bottom:Set(self.Top) elseif down > 0 then b.Top:Set(self.Bottom)
            else b.Top:Set(self.Top) b.Bottom:Set(self.Bottom) end
            b.Depth:Set(function() return self.Depth() end)
            b:DisableHitTest()
            return b
        end
        if middle then self.middle = piece(middle, 0, 0) end
        piece(upperLeft, -1, -1)
        piece(upperRight, 1, -1)
        piece(lowerLeft, -1, 1)
        piece(lowerRight, 1, 1)
        piece(left, -1, 0)
        piece(right, 1, 0)
        piece(upper, 0, -1)
        piece(lower, 0, 1)
        self:DisableHitTest()
    end,

    -- Laid round a control, `across` and `down` further out.
    Surround = function(self, control, across, down)
        local x, y = across or 0, down or 0
        self.Left:Set(function() return control.Left() - x end)
        self.Right:Set(function() return control.Right() + x end)
        self.Top:Set(function() return control.Top() - y end)
        self.Bottom:Set(function() return control.Bottom() + y end)
    end,
}
