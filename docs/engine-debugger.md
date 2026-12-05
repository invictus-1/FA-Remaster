# The simulation's side of the debugger (2026-11-28)

Chris's plan for a debugger "that will find out exactly what goes wrong in games and why and how" has four steps,
for him and the lab first and never felt while playing. The interface builds what is seen (docs/ui-*.md); this
page says what the simulation gives it. Everything here only reads the game: with any of it on, the game plays
bit for bit as without, and each part's proof is a pair of per-beat fingerprint files that are the same bytes.

| step | what it is | the simulation's part |
|---|---|---|
| A | proof that a record replays the game | `GameFingerprint` (sim/fingerprint.h), the log's count of warnings by kind (core/log.h), `tools/twocopies.py --cores` |
| C | step a replay, open a report | nothing: the host decides when a beat runs |
| B | a unit inspector | `DescribeUnit` (sim/describe.h) |
| D | a list of what happened | `GameEvents` (sim/events.h) |

## A. The game's own fingerprint

A played game keeps a light fingerprint of itself beside its replay; a replay of it compares as it plays and
says "replays to the same game" or where it parts, in which parts of the state, and which units to look at.
docs/two-copies.md, the section "The game's own fingerprint", has the form, the cost (about a tenth of a
millisecond a tick in a late four-AI game) and the tests.

`LogTallyKeep` / `LogTallyEntries` (core/log.h) give a report the game's warnings and errors by kind, each with
the game tick it first and last came at. `tools/twocopies.py --sim <replay> --cores` is the lab's check of a
report for a fault of the parallel work: one thread against all cores, the whole state of both at the first beat
that differs.

## B. What the simulation knows of one unit

`DescribeUnit(sim, id, &d)` copies out, at a beat's end, what the engine holds of a unit as plain data
(`UnitDescription`, version 1), and `DescribeUnitText(d)` writes it as about thirty lines:

- identity and states, what it is attached to and what it carries;
- its command queue and which command runs;
- the task stack with each task's state by name and what it waits for;
- movement: the navigator's goal and status, the path search's place in the queue, the steering's collision
  record, the formation, and a derived "why it stands" with the unit it brakes for or waits on;
- each weapon's target, clock, the engine's fire gate and the tick of its next shot;
- its consumption and production, the share it was granted, and whether its army is stalling;
- its intel radii and which armies know of it.

It reads no Lua and writes nothing; a call takes one to three microseconds. What the engine does not hold is
listed at the head of describe.h (the weapon script's own state, veterancy, enhancements, a shield bubble's
health: those live in the scripts). Derived facts are marked as derived, with their rule. In moho64:
`MOHO64_DESCRIBE=<id>[,<id>...][@<tick>[-<tick>]][/<every>]` logs it.

A sample, a naval factory in a pro replay: 72 % of a submarine built, its army at 0 of 1,080 mass, granted 69 %
of what it asked for: short of mass, not slow.

## D. The game's events

`GameEvents` (sim/events.h) writes what happens into a small text file beside the replay as it happens, so a
report carries the list without a second play. One event a line, tab-separated, `<tick> <kind> <fields>`:

| kind | fields |
|---|---|
| `made` | unit id, blueprint, army, builder id, "x z" |
| `done` | unit id, blueprint, army (its construction finished) |
| `lost` | unit id, blueprint, army, killer id, killer blueprint, killer army, "x z", built fraction, `killed` or `destroyed` |
| `given` | old unit id, new unit id, blueprint, from army, to army |
| `army_out` | army, its name |
| `launched` | unit id, blueprint, army, `nuke` or `tactical`, the target's "x z" |
| `long_beat` | milliseconds (a beat of 50 ms or more), then up to three of its longest stages as "stage ms" (each a tenth of the beat or more; `threads` is the scripts' threads, the AIs among them) |
| `warning` | `error` or `warning`, count so far, the message's kind (the first time a kind comes) |
| `note` | kind, text (the host's own: for example the fingerprint's parting) |
| `end` | |

The first line is `# moho64 events 1`, the build's stamp, the seed and the armies; the last is `# end <tick>`
when the game ended in order. Within a tick the lines have a fixed order, so two runs of one game write the same
bytes except for `long_beat`, which is the clock's. A unit given to another army has a `given` line and a `made`
line for its new body, and no `lost` line for the old one: per army, made minus lost minus given away is what it
has. Orders are not in the file: the replay itself holds every order.

The simulation notes each event with one line at the place where it happens (a unit made, finished, killed or
destroyed, given, an army out, a missile fired), which only copies what that place already has. Sizes: a pro
6v6's first 18 minutes are 8,800 lines and 0.4 MB. `GameEvents::Read` reads a file back for the interface; a
file cut short by a crash is read up to its last whole line. In moho64: `MOHO64_EVENTS=<file>`.

What it cannot say: a long beat's stages (the simulation keeps stage times only under the profiler), and whether
a launch's script then made its missile (that is decided in Lua).
