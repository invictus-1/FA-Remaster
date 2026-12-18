-- FA Remastered: a loaded game's view stays locked, as the game locked it, until its interface is shown.
-- The game locks the view as it makes the screen (gamemain.lua: CreateUI: LockInput above, which stops every input, the
-- keys with the pointer, and hides the cursor) and unlocks it at its first frame (OnFirstUpdate), while the interface is
-- still hidden for its opening animations under the loading picture: for those 3.5 seconds the view answered the pointer
-- and the keys, unseen, and a pointer at the edge of a full screen slid the camera away. (The rule that a pointer nobody
-- reported moves nothing and that a live window tells a new interface where the pointer stands leaves this one case: a
-- pointer that does stand at the edge when a game loads, for the window says so at once.)
-- ui/data/lua/savedgame.lua asks for the hold as a loaded game's screen is restored (RemasterKeepLockedUntilShown: it
-- locks the views that are there then, for the engine's restore of a split screen has made them anew, unlocked) and
-- ends it as the interface is shown (RemasterUnlockInputNow). Nothing is unlocked that the game did not ask for: its
-- unlocking asked meanwhile is answered then, and a lock of its own in between withdraws what it asked. Any other game
-- is as it was.
local RemasterUnlockInput, RemasterLockInput = UnlockInput, LockInput
local RemasterOpening, RemasterAsked = false, false

function UnlockInput()
    if not RemasterOpening then return RemasterUnlockInput() end
    RemasterAsked = true  -- (kept: answered as the interface is shown)
end

function LockInput()
    RemasterAsked = false  -- (the game's latest word is the one answered)
    return RemasterLockInput()
end

function RemasterKeepLockedUntilShown()
    RemasterOpening = true
    -- (the views themselves too: the engine's restore of a split screen makes them anew, and a view made anew is unlocked;
    -- the game locked the ones it made itself. Only the views: the game's own LockInput would also resume a paused game)
    if viewLeft then viewLeft:LockInput() end
    if viewRight then viewRight:LockInput() end
end

function RemasterUnlockInputNow()
    RemasterOpening = false
    if not RemasterAsked then return end
    RemasterAsked = false
    return RemasterUnlockInput()
end
