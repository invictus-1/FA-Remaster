-- FA Remastered without FAF: what is mounted for a game from the plain Steam files (ours; the program runs it as it
-- runs FAF's init file otherwise). FA_GAME is Forged Alliance's folder, found by the program (ui/app/find_game.h).
-- The first folder that has a file wins: the player's own maps and mods, the game's packed files, the game's folder.
path = {}

local function mount(folder, at)
    table.insert(path, { dir = folder, mountpoint = at })
end

-- (each map and mod by itself: a packed one, .scd or .zip, stands for a folder of its name)
local function mountEach(folder, at)
    for _, name in io.dir(folder .. '\\*') or {} do
        if name ~= '.' and name ~= '..' then
            local plain = string.gsub(string.gsub(string.lower(name), '%.scd$', ''), '%.zip$', '')
            mount(folder .. '\\' .. name, at .. '/' .. plain)
        end
    end
end

local game = string.gsub(SHGetFolderPath('FA_GAME'), '[/\\]+$', '')
local own = SHGetFolderPath('PERSONAL') .. 'My Games\\Gas Powered Games\\Supreme Commander Forged Alliance\\'
mountEach(own .. 'mods', '/mods')
mountEach(own .. 'maps', '/maps')
mount(game .. '\\gamedata\\*.scd', '/')
mount(game, '/')

hook = { '/schook' }
protocols = { 'http', 'https', 'mailto' }
