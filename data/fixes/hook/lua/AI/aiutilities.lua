-- FA Remastered (ours): a place that is not found does not end the commander's opening.
-- FAF's GetBuildLocation adds up the two numbers of the place the engine names. Where it finds none it can name an empty
-- table: the sum breaks off with a script error, and with it CommanderInitialBOAI (platoon.lua), the scripted opening of
-- FAF's own computer players. Their commander then stands with `Initializing` set and gets no other work for minutes.
-- The answer for "no place" is false, which every caller looks for. (The original does the same.)
do
    local Before = GetBuildLocation
    function GetBuildLocation(aiBrain, buildingTemplate, baseTemplate, buildUnit, eng, adjacent, category, radius, relative)
        local ok, location, whatToBuild, borderWarning = pcall(Before, aiBrain, buildingTemplate, baseTemplate, buildUnit, eng, adjacent, category, radius, relative)
        if ok then
            return location, whatToBuild, borderWarning
        end
        return false
    end
end
