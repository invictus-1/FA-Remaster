-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Three makers our windows use, from the plain game's own pictures.

local buttonPictures = {
    ['/BUTTON/large/'] = '/scx_menu/large-no-bracket-btn/large',
    ['/BUTTON/medium/'] = '/scx_menu/small-btn/small',
}

function CreateButtonWithDropshadow(parent, folder, label, pointSize, textOffsetVert, textOffsetHorz, clickCue, rolloverCue)
    return CreateButtonStd(parent, buttonPictures[folder] or buttonPictures['/BUTTON/medium/'], label, pointSize or 14,
        textOffsetVert or 2, textOffsetHorz, clickCue, rolloverCue)
end

-- A window's background: a dark ground as large as `over`, and the in-game panels' frame round it.
function CreatePlainPanel(parent, over)
    local background = Group(parent, 'plainPanel')
    LayoutHelpers.FillParent(background, over)
    local ground = Bitmap(background)
    ground:SetSolidColor('f0080c0e')
    LayoutHelpers.FillParent(ground, background)
    ground.Depth:Set(background.Depth)
    local at = '/game/panel/panel_brd_'
    local frame = import('/lua/ui/controls/ninepatch.lua').NinePatch(background, false,
        SkinnableFile(at .. 'ul.dds'), SkinnableFile(at .. 'ur.dds'), SkinnableFile(at .. 'll.dds'), SkinnableFile(at .. 'lr.dds'),
        SkinnableFile(at .. 'vert_l.dds'), SkinnableFile(at .. 'vert_r.dds'), SkinnableFile(at .. 'horz_um.dds'), SkinnableFile(at .. 'lm.dds'))
    LayoutHelpers.FillParent(frame, ground)
    frame.Depth:Set(background.Depth)
    background:DisableHitTest(true)
    return background
end

-- (the palette and the photo mode ask for their background by this name and lay it out 64 inside their panel, as the
-- pictures they were made with reach that far out: the panel here is drawn that much larger)
function CreateNinePatchStd(parent)
    local inner = Group(parent, 'plainPanelInside')
    local outer = Group(inner, 'plainPanelOutside')
    local reach = LayoutHelpers.ScaleNumber(64)
    outer.Left:Set(function() return inner.Left() - reach end)
    outer.Top:Set(function() return inner.Top() - reach end)
    outer.Right:Set(function() return inner.Right() + reach end)
    outer.Bottom:Set(function() return inner.Bottom() + reach end)
    CreatePlainPanel(inner, outer).Depth:Set(inner.Depth)
    inner:DisableHitTest(true)
    return inner
end

-- One line asked of the player: `onText(dialog, text)` gets it on Enter or Ok; Escape, Cancel or a click beside gives none.
function CreateInputDialog(parent, title, onText)
    local content = Group(parent, 'plainInputDialog')
    LayoutHelpers.SetDimensions(content, 460, 130)
    local head = CreateText(content, title, 16, titleFont)
    LayoutHelpers.AtTopIn(head, content, 12)
    LayoutHelpers.AtHorizontalCenterIn(head, content)
    local line = import('/lua/maui/edit.lua').Edit(content)
    LayoutHelpers.SetDimensions(line, 420, 22)
    LayoutHelpers.AtTopIn(line, content, 48)
    LayoutHelpers.AtHorizontalCenterIn(line, content)
    SetupEditStd(line, fontColor, 'FF18242C', highlightColor, '880085EF', bodyFont, 14, 300)
    local ok = CreateButtonWithDropshadow(content, '/BUTTON/medium/', '<LOC _Ok>Ok')
    local cancel = CreateButtonWithDropshadow(content, '/BUTTON/medium/', '<LOC _Cancel>Cancel')
    LayoutHelpers.AtBottomIn(ok, content, 4)
    LayoutHelpers.AtLeftIn(ok, content, 20)
    LayoutHelpers.AtBottomIn(cancel, content, 4)
    LayoutHelpers.AtRightIn(cancel, content, 20)

    local dialog = import('/lua/ui/controls/popups/popup.lua').Popup(parent, content)
    dialog.inputBox, dialog.content = line, content
    dialog.OnEscapePressed = function() dialog:Close() end
    local function Give()
        local text = line:GetText()
        dialog:Close()
        onText(dialog, text)
    end
    ok.OnClick = Give
    cancel.OnClick = function() dialog:Close() end
    line.OnEnterPressed = function() Give() return true end
    line.OnEscPressed = function() dialog:Close() return true end
    line:AcquireFocus()
    return dialog
end
