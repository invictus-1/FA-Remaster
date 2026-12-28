-- FA Remastered, the engine's script fixes (docs/deviations.md 32). Joined to the end of /lua/AI/GridPresence.lua when Sim::fixes is on.
--
-- Which grounds (labels) lie in a cell is asked of the map's 16 by 16 squares, by the cell's own number. On a map of 256 by 256 there
-- are only 8 by 8 cells, each as large as four squares: every cell took the grounds of a square in the map's first quarter. The first
-- mass point on ground its cell did not list ended the thread that works out who holds which part of the map, for the whole match.
-- Here a cell gets the grounds of its own four squares. On any map a mass point's ground is looked up with a search around the
-- point, which may find it just over the cell's border: the cell takes that up too.
local Marker = import("/lua/sim/markerutilities.lua")
local Nav = import("/lua/sim/navutils.lua")

-- a cell's list is made anew, never added to: it is the map's own
local function SetGrounds(self, cell, grounds)
    cell.Labels = grounds
    for ground in grounds do
        cell.Inferred[ground] = 'Unoccupied'
        cell.StatusQuo[ground] = 'Unoccupied'
        cell.CountAllied[ground] = 0
        cell.CountHostile[ground] = 0
        self.Labels[ground] = true
    end
end

local UpdateThread = GridPresence.UpdateThread
GridPresence.UpdateThread = function(self)
    if self.CellCount == 8 then
        self.Labels = {}
        for gx = 1, 8 do
            for gz = 1, 8 do
                local grounds = {}
                for x = 2 * gx - 1, 2 * gx do
                    for z = 2 * gz - 1, 2 * gz do
                        for ground in Nav.GetLabelsofIMAP('Hover', x, z) or {} do
                            grounds[ground] = true
                        end
                    end
                end
                SetGrounds(self, self.Cells[gx][gz], grounds)
            end
        end
    end

    local points, count = Marker.GetMarkersByType('Mass')
    for k = 1, count or 0 do
        local at = points[k].position
        local ground = Nav.GetLabel('Hover', at)
        if ground and ground > 0 then
            local cell = self:ToCellFromWorldSpace(at[1], at[3])
            if cell and not cell.CountAllied[ground] then
                local grounds = { [ground] = true }
                for label in cell.Labels do
                    grounds[label] = true
                end
                SetGrounds(self, cell, grounds)
            end
        end
    end
    return UpdateThread(self)
end
