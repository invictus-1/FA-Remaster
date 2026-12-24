-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Clicks on an objective's icon (campaign): with several places the camera goes to the next one at each click (the game
-- always went to the last), and an objective that is an area shows it (the game keeps no areas that come after the start).
do
    local gameTable = UpdateObjectivesTable
    function UpdateObjectivesTable(updates, onLoad)
        gameTable(updates, onLoad)
        for _, update in updates or {} do
            local item = controls.objItems and controls.objItems[update.tag]
            local now = update.updateData
            if item and update.updateField == 'target' and type(now) == 'table' and now.Type == 'Area' and now.Value then
                item.data.areas = item.data.areas or {}
                item.data.areas[now.TargetTag or 1] = now.Value
            end
        end
    end

    local function Places(data)
        local places, tags = {}, {}
        for tag in data.unitPositions or {} do table.insert(tags, tag) end
        table.sort(tags)
        for _, tag in tags do
            local at = data.unitPositions[tag]
            table.insert(places, Rect(at[1] - 20, at[3] - 20, at[1] + 20, at[3] + 20))
        end
        tags = {}
        for tag in data.areas or {} do table.insert(tags, tag) end
        table.sort(tags)
        for _, tag in tags do table.insert(places, data.areas[tag]) end
        return places
    end

    local gameItems = UpdateObjectiveItems
    function UpdateObjectiveItems(skipAnnounce)
        gameItems(skipAnnounce)
        for _, item in controls.objItems or {} do
            if item and not item.remasterClick then
                item.remasterClick = true
                local gameEvent = item.HandleEvent
                item.HandleEvent = function(self, event)
                    local known = self.data.targets and table.getsize(self.data.targets) > 0
                    local places = event.Type == 'ButtonPress' and not known and Places(self.data) or {}
                    if not places[1] then return gameEvent(self, event) end
                    PlaySound(Sound({Bank = 'Interface', Cue = 'UI_IG_Camera_Move'}))
                    self.TargetFocus = math.mod(self.TargetFocus or 0, table.getn(places)) + 1
                    GetCamera("WorldCamera"):MoveToRegion(places[self.TargetFocus], 1.0)
                end
            end
        end
    end
end
