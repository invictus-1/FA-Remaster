-- FA Remastered without FAF (ours): the init file of a game from the plain Steam files. The program has already looked
-- up what is to be mounted (ui/app/find_game.h, PlainMounts) and gives its list as the answer for FA_MOUNTS, a line
-- each: the folder or packed file, a tab, its place in the game's file tree. The first that has a file wins.
path = {}
for from, place in string.gfind(SHGetFolderPath('FA_MOUNTS'), '([^\t\n]+)\t([^\t\n]+)\n') do
    path[table.getn(path) + 1] = { dir = from, mountpoint = place }
end
hook = { '/schook' }
protocols = { 'http', 'https', 'mailto' }
