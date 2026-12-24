-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the test asked for a field that
-- nobody writes, so that a computer player short of many transports built none for it. (25 at most, as the builders beside these
-- have it: a group that dies while it waits never takes back what it asked for.)
function TransportNeedGreater(aiBrain, number)
    return (aiBrain and aiBrain.NeedTransports and aiBrain:GetNoRushTicks() <= 0 and aiBrain.NeedTransports > number
        and aiBrain:GetCurrentUnits(categories.TRANSPORTFOCUS) < 25) or false
end
