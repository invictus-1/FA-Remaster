-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The game's opening (the camera's way to the commander, the commander selected, the input freed) as a function of its
-- own, StartupSequence, which our hook of this file wraps: a loaded game puts its own camera back instead. The plain
-- game starts it as a thread inside OnFirstUpdate; the thread is caught there and started through the function.
local gameOpening = false

function StartupSequence(avatars)
    local opening = gameOpening
    gameOpening = false
    if opening then opening() end
end

local gameOnFirstUpdate = OnFirstUpdate
function OnFirstUpdate()
    local module = getfenv(1)
    local start = ForkThread
    -- (a loaded game and one whose first beats ran behind the loading screen have an opening of ours, which does not
    -- free the input: done here at once, before a loaded game's own hold on the views)
    local ours = rawget(_G, 'moho64ui_loadedGame') or rawget(_G, 'moho64ui_aheadTick')
    local caught = false
    rawset(module, 'ForkThread', function(run, ...)
        if caught then return start(run, unpack(arg)) end
        caught = true
        gameOpening = run
        return start(function()
            StartupSequence(GetArmyAvatars())
            if gameOpening and not ours and not IsNISMode() then import('/lua/ui/game/worldview.lua').UnlockInput() end
            gameOpening = false
        end)
    end)
    local ok, why = pcall(gameOnFirstUpdate)
    rawset(module, 'ForkThread', nil)
    if not ok then error(why, 0) end
    if ours and not IsNISMode() then import('/lua/ui/game/worldview.lua').UnlockInput() end
end
