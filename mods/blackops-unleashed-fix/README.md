# BlackOps Unleashed fix (FA Remastered)

A fix for **BlackOps FAF: Unleashed**, version 26 (uid `9e8ea941-c306-aaaf-b367-u00000026000`), by Exavier Macbeth,
lt_hawkeye and orangeknight. It contains none of the mod's files and needs it to be installed and enabled. The original
mod is never changed in place; this fix sits beside it.

## What it changes

- An Aeon Tempest that is killed on the water sinks and leaves its wreck. The mod's script of the Tempest calls two
  functions that today's FAF no longer has; it broke off with a script error before the unit's own death, and the dead
  ship stayed afloat for the rest of the match.
- The drone of the Seraphim drone station (BSB5205) disappears when it is shot down over land. It kept its engine effects
  in a plain list where today's FAF expects one that can empty itself; its death broke off and the dead drone lay on the
  map for the rest of the match.
- The Aeon and UEF anti-teleport towers (BAB4209, BAB4309, BEB4209, BEB4309) switch themselves off
  when their owner has no energy left and on again from 3,000, as the Cybran and Seraphim ones do. Their scripts asked a
  field for the energy that nobody fills in, and ended at the first look.

## Games and replays

The fix is a mod of its own, recorded in each game's mod list like any other. Replays of games played without it play
without it. The interface adds it to new games where BlackOps FAF: Unleashed is enabled.
