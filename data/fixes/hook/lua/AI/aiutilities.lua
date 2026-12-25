-- FA Remastered (ours): FAF's own computer players build at the place the engine found.
-- A place from FindPlaceToBuild is {x, z, distance}, and a base template's entry may be {x, z} alone. FAF's
-- GetBuildLocation takes the third number for z when the place is relative to the builder and not beside another
-- building: with an entry of two numbers it breaks off with a script error, and with it CommanderInitialBOAI
-- (platoon.lua), the scripted opening of FAF's own computer players; their commander then stands with `Initializing` set
-- for minutes. With an entry of three the z is lost. That one case is answered here; every other goes to FAF's function.
-- (The original does the same.)
do
    local Before = GetBuildLocation
    function GetBuildLocation(aiBrain, buildingTemplate, baseTemplate, buildUnit, eng, adjacent, category, radius, relative)
        if adjacent or not relative then
            return Before(aiBrain, buildingTemplate, baseTemplate, buildUnit, eng, adjacent, category, radius, relative)
        end
        local structure = aiBrain:DecideWhatToBuild(eng, buildUnit, buildingTemplate)
        local from = eng:GetPosition()
        local place = aiBrain:FindPlaceToBuild(buildUnit, structure, baseTemplate, true, eng, nil, from[1], from[3])
        if not place then
            return place, structure, false
        end
        local x, z = place[1] + from[1], place[2] + from[3]
        local area = ScenarioInfo.PlayableArea or {0, 0, ScenarioInfo.size[1], ScenarioInfo.size[2]}
        local nearBorder = x - area[1] <= 8 or z - area[2] <= 8 or x >= area[3] - 8 or z >= area[4] - 8
        return {x, z, 0}, structure, nearBorder
    end
end
