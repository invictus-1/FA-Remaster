-- FA Remastered, the engine's script fixes (docs/deviations.md 32). Joined to the end of /lua/AI/GridPresence.lua when Sim::fixes is on.
--
-- A mass point close to the border of a cell may belong to ground (a label) of the cell beside it: the search for a point's
-- ground looks around it, the cells' lists hold only their own. Such a point ended the thread that works out who holds which
-- part of the map, in its first round: an AI on such a map never knew it for the whole match. The cell takes that ground up.
local Marker = import("/lua/sim/markerutilities.lua")
local Nav = import("/lua/sim/navutils.lua")

local UpdateThread = GridPresence.UpdateThread
GridPresence.UpdateThread = function(self)
    local points, count = Marker.GetMarkersByType('Mass')
    for k = 1, count or 0 do
        local at = points[k].position
        local ground = Nav.GetLabel('Hover', at)
        if ground and ground > 0 then
            local cell = self:ToCellFromWorldSpace(at[1], at[3])
            if cell and not cell.CountAllied[ground] then
                local own = { [ground] = true }  -- (a list of its own: the cell's is the map's)
                for label, there in cell.Labels do
                    own[label] = there
                end
                cell.Labels = own
                cell.Inferred[ground] = 'Unoccupied'
                cell.StatusQuo[ground] = 'Unoccupied'
                cell.CountAllied[ground] = 0
                cell.CountHostile[ground] = 0
                self.Labels[ground] = true
            end
        end
    end
    return UpdateThread(self)
end
