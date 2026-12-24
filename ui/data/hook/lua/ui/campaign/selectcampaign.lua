-- FA Remastered (this program's own code, a hook: the game's files stay as they are).
-- Escape in one of the campaign's films skips it. The menu that was left before had still its own answer to the key ("Are you
-- sure you'd like to exit?"), which came up under the film and kept the key from it.
do
    local function Films()
        import('/lua/ui/uimain.lua').SetEscapeHandler(function() end)
    end
    local gameTimeline = TimelineFMV
    function TimelineFMV(toOpSelect)
        gameTimeline(toOpSelect)
        -- (this film takes no key before it is loaded: one that is missing or cannot be read left a black screen for good)
        local leave = DoExit
        import('/lua/ui/uimain.lua').SetEscapeHandler(function() leave() end)
        if not DiskGetFileInfo('/movies/timeline.sfd') then leave() end
    end
    local campaignMovies = import('/lua/ui/campaign/campaignmovies.lua')
    if not rawget(campaignMovies, 'RemasterFilm') then
        local gameFilm = campaignMovies.PlayCampaignMovie
        rawset(campaignMovies, 'RemasterFilm', true)
        campaignMovies.PlayCampaignMovie = function(movie, over, exitBehavior, cue, voice)
            Films()
            return gameFilm(movie, over, exitBehavior, cue, voice)
        end
    end
end
