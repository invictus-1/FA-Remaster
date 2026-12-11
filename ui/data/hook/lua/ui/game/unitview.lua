-- FA Remastered: the ability box after a change of the interface's layout or skin. SetLayout makes the box's border anew
-- while the unit view is see-through (no unit under the mouse, none selected), and the new border is opaque: an empty
-- box stayed on the screen until a unit was next pointed at. It takes the view's own opacity.
local RemasterSetLayout = SetLayout
function SetLayout(layout)
    RemasterSetLayout(layout)
    if controls.bg and controls.bg:GetAlpha() < 1 then
        controls.bg:SetAlpha(controls.bg:GetAlpha(), true)
    end
end
