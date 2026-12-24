# Playing without FAF: what our interface needs beside the plain game

Our hooks (`ui/data/hook`) and windows (`ui/data/lua`) were written for the game's Lua files as FAF has them. The plain
Steam files lack some of the functions they use. This folder gives them, and it is loaded ONLY when the player's files
are the plain ones (`ui/app/main.cpp`: no `/lua/version.lua`): with FAF nothing here is read.

* `hook/`   one more hook folder, read after the game's own file and before ours of the same path.
* `files/`  files that FAF has and the plain game does not (mounted at `/`).

Some of the hooks also mend faults the original's own scripts have (each file says which at its head): the order buttons
stay lit, announcements wait for each other, a window kept from a larger screen opens on this one, and so on.
`ui/tests/old_faults.lua` and `old_faults_menu.lua` check them; `original_calls.lua` the calls the original's program makes.

Rules: everything here is ours, written from what OUR scripts ask of a function. No line of FAF's or of the game's is
copied. What the plain game cannot do (FAF's unit spawner search, its reclaim labels, its score graphs, its mods list)
is not rebuilt: the hooks of those files are never loaded, as the files do not exist.
`ui/tests/plain_names.py` checks that every name our scripts take from the game's files is in the plain ones or here.
