-- FA Remastered: this dialog's message says so when a file was made with other game files than the ones played now
-- (this file is a hook: the program reads it after the game's /lua/ui/dialogs/saveload.lua, whose local UIUtil this is).
UIUtil = import("/moho64ui/lua/otherfiles.lua").WithReason(UIUtil)
