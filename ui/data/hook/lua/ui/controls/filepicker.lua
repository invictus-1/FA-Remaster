-- FA Remastered: a Size column in the Save and Load windows (this file is a hook: the program reads it after the game's
-- /lua/ui/controls/filepicker.lua, which stays as it is; the two are one chunk). A long game's save is about 1 GB.
do
    local size = {title = 'Size', width = 80, key = 'size'}  -- (no sortby: the list sorts by name, owner or date)
    columConfigurations[3] = {
        {title = '<LOC _Name>', width = 327, sortby = 'name', key = 'name'},
        size,
        {title = '<LOC Date>', width = 140, sortby = 'TimeStamp', key = 'date'},
    }
    columConfigurations[4] = {
        {title = '<LOC _Name>', width = 189, sortby = 'name', key = 'name'},
        {title = '<LOC tooltipui0147>', width = 120, sortby = 'profile', key = 'owner'},
        size,
        {title = '<LOC Date>', width = 140, sortby = 'TimeStamp', key = 'date'},
    }

    function SizeText(bytes)
        local mb = bytes / 1048576
        if mb >= 1000 then return string.format('%.1f GB', mb / 1024) end
        return string.format('%d MB', math.max(1, math.floor(mb + 0.5)))
    end

    -- Escape with nothing in the name's field: the field, which has the keys, only gave them up, and a second Escape closed the
    -- window (2026-12-25). The window it stands in answers at once: the one MakeInputModal gave an Escape. A name typed or chosen
    -- goes first, as before.
    local function EscapeCloses(edit)
        edit.OnEscPressed = function(control, text)
            if text ~= '' then return false end
            local window = control:GetParent()
            while window and not window.oldHandleEvent do window = window:GetParent() end
            if not window then return false end
            window:HandleEvent({Type = 'KeyDown', KeyCode = 27, Modifiers = {}})
            return true
        end
    end

    local Base = FilePicker
    FilePicker = ClassUI(Base) {
        SetTabConfiguration = function(self, id)
            if self._filenameEdit then EscapeCloses(self._filenameEdit) end
            if self._fileType ~= 'SaveGame' and self._fileType ~= 'CampaignSave' then
                return Base.SetTabConfiguration(self, id)
            end
            Base.SetTabConfiguration(self, id + 2)
            for _, tab in self._tabs do
                if tab.tabData == size then  -- (it has no click, but looks like the others)
                    tab:SetTexture(UIUtil.UIFile('/dialogs/sort_btn/sort_btn_up_m.dds'))
                    tab.lcap:SetTexture(UIUtil.UIFile('/dialogs/sort_btn/sort_btn_up_l.dds'))
                    tab.rcap:SetTexture(UIUtil.UIFile('/dialogs/sort_btn/sort_btn_up_r.dds'))
                end
            end
            local list = self._filelist
            if list.sized or not list.CreateOptionElements then return end
            list.sized = true
            local create = list.CreateOptionElements
            list.CreateOptionElements = function()
                create()
                -- (the game fills and colours a line's date last: the size goes with it)
                for i, line in self._filelistObjects do
                    local date, sizeText, at = line.date, line.size, i
                    local setText, setColor = date.SetText, date.SetColor
                    date.SetText = function(control, text)
                        setText(control, text)
                        local file = text ~= '' and self._currentFiles[at + list.top]
                        local info = file and GetSpecialFileInfo(file[1], file[2], self._fileType)
                        sizeText:SetText(info and SizeText(info.SizeBytes) or '')
                    end
                    date.SetColor = function(control, color)
                        setColor(control, color)
                        sizeText:SetColor(color)
                    end
                end
            end
        end,
    }
end
