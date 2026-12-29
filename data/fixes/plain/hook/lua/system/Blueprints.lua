-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a map's
-- own blueprints load with the rules.
--
-- The stock LoadBlueprints reads /effects, /env, /meshes, /projectiles, /props and /units, and the mods; a map's folder it
-- does not (FAF's does). Trees and rocks of a map's own had then no prop in the match at all, only their picture: no
-- reclaim, no falling tree, nothing in a unit's way (Seton's Clutch Remastered: 11,746 of 11,748). The host writes the
-- map's folder into its own Game.prefs in memory (PreGameData, sim/session.h kGamePrefsPath), for both games.
do
    local loading = false

    local function MapFolder()
        local prefs = {}
        local ok, why = pcall(doscript, '/preferences/Game.prefs', prefs)
        if not ok then WARN('Blueprints.lua: the map\'s folder is not known: ', why) end
        return ok and prefs.PreGameData and prefs.PreGameData.CurrentMapDir
    end

    -- (called once the game's files and the mods' are in, before the props' meshes are taken out of them)
    local ExtractAllBefore = ExtractAllMeshBlueprints
    function ExtractAllMeshBlueprints()
        local folder = loading and MapFolder()
        loading = false
        if folder then
            local files = DiskFindFiles(folder, '*.bp')
            for _, file in files do
                BlueprintLoaderUpdateProgress()
                safecall('loading map blueprint ' .. file, doscript, file)
            end
            LOG('Blueprints of the map itself: ', table.getn(files), ' files from ', folder)
        end
        ExtractAllBefore()
    end

    local LoadBefore = LoadBlueprints
    function LoadBlueprints()
        loading = true
        LoadBefore()
        loading = false
    end
end
