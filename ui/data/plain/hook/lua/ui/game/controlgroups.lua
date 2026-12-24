-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A group whose last unit died leaves no hole in the bar: the others move up at once, not at the next change.
function CheckGroups()
    local lay = false
    while controls.container do
        local before = table.getsize(controls.groups)
        for _, group in controls.groups do group:UpdateGroup() end
        lay = lay or table.getsize(controls.groups) ~= before
        -- (laying them out shows the bar: not while it is folded in or the interface is hidden)
        if lay and not controls.container:IsHidden() then
            lay = false
            import(UIUtil.GetLayoutFilename('controlgroups')).LayoutGroups()
        end
        WaitSeconds(1)
    end
end
