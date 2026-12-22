-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- One damaged map among the player's own (a line of its files that cannot be read) stopped the whole list of maps, and
-- with it Game Options. Such a map is left out of the list, named once in the log; all others are there.
local told = {}

local function Tried(what, file, ...)
    local ok, result = pcall(what, unpack(arg))
    if ok then return result end
    if not told[file] then
        told[file] = true
        WARN("FA Remastered: the map file " .. file .. " cannot be read, the map is left out: " .. tostring(result))
    end
end

local gameLoadScenario = LoadScenario
function LoadScenario(file)
    return Tried(gameLoadScenario, tostring(file), file)
end

local gameIsScenarioPlayable = IsScenarioPlayable
function IsScenarioPlayable(scenario)
    if type(scenario) ~= 'table' or type(scenario.name) ~= 'string' then return false end
    local ok, playable = pcall(gameIsScenarioPlayable, scenario)
    return ok and playable
end

local gameGetStartPositions = GetStartPositions
function GetStartPositions(scenario)
    return Tried(gameGetStartPositions, tostring(scenario.save), scenario) or {}
end
