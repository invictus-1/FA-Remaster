
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): what a computer player's
-- engineer or factory does next. Every job on the list had all its conditions worked out (how many of what stands where), and only then it
-- was asked whether its rank counts and whether this builder can do it at all: nine tenths of all the time spent in scripts in a long
-- match. The cheap questions come first now; from the same answers follows the same choice. (An answer is kept for the beat it was worked
-- out in. With fewer questions it is now and then worked out a moment later in that beat, so a match does not run exactly as before.)
function JobsThatFit(manager, jobs, params, fits)
    local best, list = nil, {}
    for k, job in jobs do
        local rank = job:GetPriority()
        if best and rank < best then break end
        if rank > 0 and (not best or rank == best) and fits(manager, job, params) and job:GetBuilderStatus() and
            manager:BuilderParamCheck(job, params) then
            best = rank
            table.insert(list, k)
        end
    end
    return list
end

function BestJob(manager, kind, params, fits)
    local data = manager.BuilderData[kind]
    if not data then error('GetHighestBuilder: no jobs of the kind ' .. tostring(kind)) end
    manager.NumGet = manager.NumGet + 1
    local list = JobsThatFit(manager, data.Builders, params, fits)
    return list[1] and data.Builders[list[Random(1, table.getn(list))]] or false
end
