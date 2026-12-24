-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the test asked for a field that
-- nobody writes, so that a computer player short of many transports built none for it.
function TransportNeedGreater(aiBrain, number)
    return (aiBrain and aiBrain.NeedTransports and aiBrain:GetNoRushTicks() <= 0 and aiBrain.NeedTransports > number) or false
end
