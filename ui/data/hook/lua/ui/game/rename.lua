-- FA Remastered: the name goes to the unit the window was opened for (this file is a hook: the program reads it after the
-- game's /lua/ui/game/rename.lua, which stays as it is; the two are one chunk). The game asks for the selected unit only
-- when the name is given: with another unit selected meanwhile that one was named, and with the unit lost it ended in a
-- script error and the window stayed open.
do
    local selected, open, named = GetSelectedUnits, ShowRenameDialog, false
    local nobody = {{ SetCustomName = function() end }}
    function GetSelectedUnits()  -- (this file's own: what the window's buttons ask)
        if named and not named:IsDead() then return { named } end
        return nobody
    end
    function ShowRenameDialog(currentName)
        if not dialog then
            local units = selected()
            named = units and units[1] or false
            if not named then return end
        end
        open(currentName)
    end
end
