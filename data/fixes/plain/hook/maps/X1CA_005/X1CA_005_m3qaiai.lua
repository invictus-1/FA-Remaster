-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- groups QAI sends against the Megalith and the commander stood at their base when their target had changed between land and water
-- before they were ready: the patrol they get then is in a file this one never asked for.
ScenarioFramework = import('/lua/ScenarioFramework.lua')
