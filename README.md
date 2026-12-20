# Zanzo

A native mod for TEKKEN 8: when an attack whiffs **because you sidestepped it**, an afterimage of your fighter
(残像, *zanzō*) stays a fraction of a second where the attack was aimed (a sound is planned, not written yet). Nothing
shows when an attack misses for another reason (range, crouching, backdash), and nothing changes in the gameplay.

> **Status: in development, not released.** The mod reads both fighters every frame and judges every attack of both
> (the evade rule: `EVADE` / `NO_EVADE` lines): an attack that whiffs while the defender stepped (at its start or during
> its start-up), in range, not a throw nor homing, is an evade. When a fighter starts a sidestep or a sidewalk (the
> CPU's too, never on a jump or a crouch), an echo of it follows it `ghost_delay` frames late, unseen: a copy of the
> fighter (body, costume parts, rigid pieces) that replays its pose and its place. The echo is shown at the anticipated
> verdict, 5 frames before the attack's first active frame, when it foresees the evade, or else at the frame the `EVADE`
> is given (the frame after the attack's active window, the first where no contact can still come); if the attack
> then touches, it fades out in 4 frames. It follows the fighter at the game's 60 frames a second while it fades out,
> waits where the fighter stands, and is dropped unseen if no evade comes (`evade = 0` shows one on every step). Played
> and validated in Practice: the six first steps of the evade detection (2026-12-16), the reactivity work (one pose a
> frame on screen, frozen only where the fighter stands) and the corrections of the code review (2026-12-17); the
> anticipated verdict in the log (2026-12-18). Written since and not played yet: the rule as the user set it on
> 2026-12-18, the afterimage at the anticipated verdict and its fade-out (`evade_ahead`). To come: the just evade's
> colour, the sound, a test online (rollbacks), and a ghost material every match loads (J2, paused: the game's effect
> materials are drawn grey and opaque on animated meshes; a character material with a fade of its own works,
> `ghost_base` tries others live).

Zanzo is a `.asi` loaded by the [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
(`dinput8.dll`). It does not need T8VFX or T8Mods, and works next to
[MishimaSparks](https://github.com/antoineZam/T8_VFXMods), whose engine layer it reuses (MishimaSparks 0.5.0,
`T8_VFXMods` commit `0ec1f66`).

## Milestones
| | Goal | State |
|---|---|---|
| J0 | Preparation: engine layer, names of the Unreal functions to call, test moves | done |
| J1 | Spike: a frozen copy of the fighter on every sidestep (no detection) | works; colours and glasses missing |
| J2 | Ghost material: translucent, tinted, fading | paused: a character material with its own fade works, not yet one every match loads; the delayed echo is written |
| J3 | Measure the evade (positions, active frames, contact) and prove the rule outside the mod | in progress: both player structs recorded in Practice (`record`) and searched offline (`tools/find_fields.py`): the sidestep state, the attack type, the hit outcome, the move's active window and where each fighter stands and faces are found; the mod reads them every frame (`log_state`); the rule's thresholds are measured |
| J4 | The real mod: evade detection, afterimages, sound, settings | started: the evade rule judges each attack of both fighters (`log_evade`); the afterimage is shown only on an evade (`evade`, `evade_sides`) |
| J5 | Test matrix, performance, release | — |

## Build
Visual Studio Build Tools 2019 or later with the C++ x64 tools. C++20, `/W4 /WX`, `/sdl`, Control Flow Guard, CET
compatible; the `.asi` imports `KERNEL32` only.

```
build.bat          build\Zanzo.asi, and the black mist's images (mist\Zanzo_*.png) copied next to it
build.bat test     the mod and the tests of tests\tests.txt, then runs them (static_scan reads the game exe on
                   disk; without the game it is skipped)
```

Without Visual Studio (Linux, a cloud session), `tools/xcheck.sh` compiles everything with clang for MinGW and runs
the checks: clang-format, clang-tidy, ruff and mypy on the Python tools, shellcheck. GitHub Actions runs both on
every push (`.github/workflows/ci.yml`).

Before a milestone that calls new engine functions, check that the game has them (Python 3.8+, nothing to install):

```
python tools\check_names.py ["...\Polaris-Win64-Shipping.exe"]
```

It looks in the exe on disk for every class, function and property listed in `src/needs.cpp`. In game, `Zanzo.log`
lists the same names found by reflection, with each function's parameters (`UNREAL` lines, at the first match).

To look for what the game already has (for instance a native afterimage, before writing one), `tools/find_names.py`
lists the names of the exe that contain some words, case ignored:

```
python tools\find_names.py afterimage zanzo ghost trail silhouette [--exe "...\Polaris-Win64-Shipping.exe"]
```

## Try a development build
Game closed: copy `build\Zanzo.asi` and the images `build\Zanzo_*.png` (the black mist's: `ghost_texture` names
them) into `TEKKEN 8\Polaris\Binaries\Win64` (the Ultimate ASI Loader's
`dinput8.dll` must be there, as MishimaSparks installs it). `Zanzo.ini` is written at the first start; `Zanzo.log`
says what the mod found and did. Remove `Zanzo.asi` (and its `.ini` / `.log`) to uninstall.

Only the mod's own thread writes `Zanzo.log`. A line of the game thread (`STATE`, `EVADE`, `GHOST_*`...) is copied
into a queue in memory (256 KiB, made once, no lock) and written within a tenth of a second: the game never waits for
the disk. Each line keeps the time it was logged at, and each thread's lines their order. Should the queue ever be
full, a line is dropped rather than waited for, and a `LOG … line(s) of the game thread dropped` line says how many.
At a normal exit the queue is written; on a crash, up to a tenth of a second of the game thread's lines can be missing.
A log stops at 64 MiB (a session of the step tests made 3 MB): its last line says so (`LOG 64 MiB reached`), and the
next save of `Zanzo.ini` with `log = 1` starts a new one, the full one kept as `Zanzo.prev.log`.

Offline only until it has been tested online. It changes no byte of the game: one entry of a vtable in memory.

`Zanzo.ini` is re-read when saved, so the afterimages can be tuned while playing (Training is the easiest place). A
save is in force within a fifth of a second: the mod looks every tenth of a second and reads the file once its write
time and size are the same at two looks, so a save caught half-way (an editor empties the file, then writes it) is
never read. `enabled = 0` switches the whole mod off: an afterimage on screen goes at the fighters' next frame (its
`GHOST_ECHO` line says `the mod is switched off`). After a failed game call (`GHOST_OFF`), the copies stay off until the
next match: the one on screen is hidden too, unless the call faulted inside the engine (no other call is made there).
| Key | Default | |
|---|---|---|
| `ghosts` | 1 | the afterimages on (1) or off (0): one for a fighter that starts a sidestep or a sidewalk (the game's sidestep state: the CPU's steps too, none on a jump or a crouch) |
| `evade` | 1 | 1: the afterimage only when the step evades an attack (followed unseen, shown on the evade rule's `EVADE`, dropped otherwise); 0: on every step |
| `evade_sides` | `both` | whose evades show one: `both`, `p1` or `p2` |
| `ghost_frames` | 40 | how long an afterimage stays once shown, in frames (whole for the first half with `ghost_fade`) |
| `ghost_delay` | 8 | how many frames late it replays the fighter's moves (1 to 30); it waits where the fighter stops, short of it, and follows its next movements |
| `ghost_material` | 0 | 0: the ghost material, built on `ghost_base`; -1: the fighter's own materials (J1's look); N: the material numbered N in `Zanzo.log` (`MAT_BASE`, `MAT_INSTANCE` lines, numbers valid for one session) as the base |
| `ghost_red`, `ghost_green`, `ghost_blue` | 0.25, 0.6, 1 | the ghost's colour |
| `ghost_opacity` | 0.6 | its opacity when it appears |
| `ghost_fade` | 1 | it is shown whole for the first half of `ghost_frames`, then fades out |
| `ghost_base` | `MI_CH_okm_exp_smf_body_c, MI_Eye_Blur_AO` | the material the ghost is built on, by name (any loaded material: the match's fighters bring theirs, `ghost_base_path` loads more); a list takes the first one loaded: E1 (Clive's grey, its own fade), else the blue eye shadow every match loads |
| `ghost_base_path` | a placeholder (skipped) | materials loaded by their path at each match start and kept loaded for the session (`GHOST_LOADED … in N ms`), so that E1 is there without Clive: `/Game/…/MI_x.MI_x` as `GHOST_PARAMS` (`path …`) or `SKEL_PARAMS` give it; an item not starting with `/` is skipped |
| `ghost_color_params` | `Blur color` | the base's colour parameters, given the ghost's colour (a list: `BaseTexColor, BaseTex2Color`) |
| `ghost_opacity_params` | `Fade_Opacity, Opacity` | the base's opacity parameters, faded from `ghost_opacity` to 0 (a list) |
| `ghost_scalars` | (none) | other parameters set when the ghost appears: `BaseTexTilingU = 0, BaseTexTilingV = 0` |
| `ghost_texture` | `Zanzo_mist.png` | black mist: images of the `.asi`'s folder put on the ghost material, imported once a session (`ImportFileAsTexture2D`, `GHOST_TEXTURE <file> -> <texture> WxH in N ms`) and again at a match start when the file was saved since; a pattern (`Zanzo_mist_flip_*.png`) makes a flipbook, its images in the order of their names; `Zanzo_test_checker.png`, `Zanzo_test_uv.png` show how the base lays a texture; empty: the base's own |
| `ghost_texture_params` | `*` | the base's texture parameters given the image (a list); `*`: every one the base and its parents bind (`GHOST_PARAMS … ghost_texture_params '*' -> [...]`, `GHOST_TEXTURE_SET` says what was set) |
| `ghost_texture_frame_ticks` | 3 | a flipbook's frames per image |
| `ghost_texture_scroll` | (none) | scalars of the base moved every frame while the ghost is seen, `Name = speed` in texture widths a frame, kept in 0 to 1: `PanU = 0.002, PanV = -0.001` |

The last four make a new base a matter of the `.ini`: `GHOST_PARAMS` in `Zanzo.log` says, at each match and each
save, whether the base is loaded and which parameter names exist (a name the game has not loaded is not set). Each
save gives the next copies a fresh material: a parameter taken out of the `.ini` goes back to the base's value.

For the evade detection (J3), `record = 1` writes both fighters' data at every frame into
`Zanzo-<date>-<time>.rec` next to the `.asi` (`RECORD` lines in the log; `record = 0` stops it, each switch to 1
starts a new file, never over an earlier one: two in the same second are `…-2.rec`, `…-3.rec`). A short scene played
in Practice is then searched offline for where the game keeps the sidestep, the kind of attack and its outcome on the
defender, and where each fighter stands and faces (judged against the fighter's root component, whose location each
frame holds, and the other fighter's direction):

```
py tools\find_fields.py "...\Win64\Zanzo-20261215-224500.rec"
```

What it found (first recording, 2026-12-15) is read every frame; `log_state = 1` writes a `STATE` line for each side
whenever it changes: the move and its active frames, the attack type, the sidestep state (or how the move tracks),
the hit outcome, then where the side stands and faces, how far the other side is and how far each is off the other's
facing. A line also comes at each move's first active frame, where the evade rule measures range and line (C5, C6).
The facing is the axis of the fighter's moves: it follows the other fighter when walking and during an attack's
start-up, and holds while the fighter stands (a dummy does not turn when circled). The sidestep state is what starts
an afterimage.

The evade rule judges every attack of both fighters from these fields (in the log with `log_evade = 1`, the default):
once the attack's active window is over, an `EVADE` line if it missed because the defender stepped aside (it touched
nothing, it is not a throw nor homing, the defender was in a step when it started or at any frame of its start-up up to
its first active frame, and within range then; the user's rule of 2026-12-18: no angle), otherwise a `NO_EVADE` line
with the first condition that failed (`throw`, `homing`, `hit`, `blocked`, `not_stepping`, `out_of_range`), then the
step that counted and what the defender was doing at the attack's first active frame (its move, its step, its simple
state, its own attack):

```
EVADE P2 vs P1 move 1552 active 10-10: distance 71, angle 2.5 -> 42.8, step 8 frames before -> evaded | P1 in move 2264: sidestep, simple 1
```

`STATS EVADE` lines count them by reason when the match is left, then say how soon they came: how many frames after
the attack's first active frame the `EVADE`s were given (the frame after the active window: the first where no contact
can still come, since a defender's contact sometimes shows one frame late), and how often and how long the pair
waited for the attacker's reading of the frame. Both fighters are judged once a game frame, with both readings of that
frame (each fighter's new frame comes at its own pass of the hook).

Those verdicts are what show the afterimage (`evade = 1`, the default). The rule also gives an **anticipated
verdict** (`evade_ahead`, 5 by default): at the attack's frame `evade_ahead` frames before its first active frame (as
early as can be for a shorter start-up, said `(the earliest)`), before any contact can be known. The defender counts as
stepping if it was in a step when the attack started or at any frame since, even if that step is over by then; in
place of the contact, it judges the line: the defender at most `evade_start_angle` off the attacker's facing when the
attack started, and at least `evade_angle` off it at the first active frame, as range is, on where both fighters will
be then, each going on as it went over its last frame. Its `EVADE` shows the defender's echo, followed unseen since
its step began, at once (`GHOST_SHOW P1 on ANTICIPATE P2 vs P1 move 1552 (2 frame(s) before its first active frame):
seen from frame 9 of its step for 40 frames, following the fighter`): 3 frames sooner than the verdict for a jab. The
verdict's `EVADE` keeps it shown; an `EVADE` the anticipated verdict did not foresee (a step begun after it, a step
still in line then, a defender off the axis from the start) shows it then (`GHOST_SHOW P1 on EVADE P2 vs P1 move 1552
(at the verdict): …`), so that no evade goes without its afterimage. If the attack touches the defender after an
anticipated `EVADE` (as soon as the contact shows), or the verdict refuses it (homing seen later, out of range), or
the attack ends before its first active frame, the echo fades out in 4 frames, still following the fighter, then is
hidden again (`GHOST_CANCEL P1 on P2 vs P1 move 1552 (hit after its anticipated EVADE): fading out over 4 frames from
frame 12 of its step`); another evade during the fade has it whole again, a later one shows it for a whole life. Online,
a rollback that undoes the frame it was shown at fades it out the same way (`(withdrawn by a rollback)`), until the
replay decides. With `evade_ahead = 0`, the echo is shown at the verdict only. It stays `ghost_frames` from its
reveal. An echo whose step ends with no `EVADE` is dropped unseen (its `GHOST_ECHO` line says `no evade`; it waits
while an attack begun during the step, or with the defender stepping, is still to be judged). `GHOSTS echoes=… shown=…
| reveals: … ahead, … at the verdict; faded out: … refused, … ended, … withdrawn | poses while seen: … new, … waiting`
at the end of a match counts the echoes followed, those seen, the reveals and fade-outs, and the frames they were
seen: a new pose (one a frame, 60 a second, while the fighter moves) or the same one while waiting (the fighter
stands, or there is no copy of `ghost_delay` frames ago yet). Each `GHOST_ECHO` line says it for its echo (`shown from
14 (38 new pose(s), 2 waiting)`). The echo waits only where the fighter stands (it moves its body less than 0.5 cm a
frame): it never holds its pose while the fighter goes on, nor jumps over what it did.

An `ANTICIPATE` line says the anticipated verdict (where the defender is now, where it will be, the step that counted,
and `evaded`, `JUST` or why not: `not_stepping`, `out_of_range`, `not_in_line`, `still_in_line`, `homing`, `throw`);
an `ANTICIPATED` line says what the attack then did (`whiffed`, `hit`, `blocked`, or that it ended before its first
active frame) and what the verdict said, and how many frames later:

```
ANTICIPATE P2 vs P1 move 1552 active 10-10 at move frame 8, 2 frame(s) ahead: distance 80, angle 2.5 -> 30.1 now -> 41.2, step 9 frames before (stepping from move frame 1, still) -> evaded
ANTICIPATED P2 vs P1 move 1552 active 10-10: evaded 2 frame(s) ahead -> whiffed; the verdict: EVADE (evaded), 3 frame(s) later
```

`STATS ANTICIPATE` lines count them by reason when the match is left, then what became of the afterimage their
`EVADE`s showed (confirmed by the verdict's `EVADE`, and how much sooner; or taken away: `hit`, `blocked`, refused by
the verdict, ended before the first active frame), and the verdict's `EVADE`s that showed it themselves, by what the
anticipated verdict said (`none given` with `evade_ahead = 0`).

`STATS TIME` at the end of a match says what the mod cost the game thread: the passes of the hook without a new frame
of a fighter, and those with one, whole and in their parts (reading the fighters, the evade rule, the rule at the
passes that gave an anticipated verdict, the afterimage with no echo, an echo followed unseen, an echo shown, an echo
fading out after a cancel), each as
runs, mean and longest in microseconds; then each fighter's frame intervals (16.7 ms at 60 frames a second), with those
under half a frame and over one and a half.

The thresholds were measured in Practice and are re-read when saved, as the other keys:
| Key | Default | |
|---|---|---|
| `evade_max_distance` | 130 | the defender at most this far at the attack's first active frame, in cm (0: any distance); Reina's jab hit up to 110 cm, was blocked at 122 |
| `evade_start_angle` | 30 | the anticipated verdict only: the defender at most this far off the attacker's facing when the attack starts, in degrees, or the verdict decides (an attack turns toward the defender during its start-up: jabs that hit started up to 25 degrees off); 180: any angle |
| `evade_angle` | 25 | the anticipated verdict only: the defender at least this far off the attacker's facing at the first active frame, in degrees (evades seen: 38 to 73) |
| `evade_just_window` | 6 | a step begun at most this many frames before the first active frame makes a just evade (`JUST`) |
| `evade_ahead` | 5 | the anticipated verdict this many frames before the first active frame (`ANTICIPATE`): its `EVADE` shows the afterimage then; 0: none, the afterimage at the verdict only |

An `.ini` written by an older build lacks the newer keys: they take their defaults until added (or delete the file to
get a new one, with every key).

## Layout
| Path | |
|---|---|
| `src/mem`, `ue`, `game`, `hook`, `fighters`, `track` | engine layer from MishimaSparks: safe memory reads, Unreal objects / names / reflection / `ProcessEvent`, battle data, vtable hook, fighter actors, per-frame tracking with rollbacks |
| `src/log`, `src/logring.h` | `Zanzo.log`, written by the watch thread only; the other threads' lines go through a queue of a fixed size that never locks, allocates nor waits (`logring`, pure logic) |
| `src/settings` | `Zanzo.ini`, re-read when saved |
| `src/ghosts` | the copies' host actor, spawned at each match, and each side's echo, started when the side's step begins: a ring of `ghost_delay` + 1 copies made a copy a frame after the spawn (`GHOST_HOST P1 ring ready: … the longest frame's build … us`), the fighter copied into one each frame, the one of `ghost_delay` frames ago shown once the evade rule says the side evades (`GHOST_SHOW`), faded out when that does not stand (`GHOST_CANCEL`) |
| `src/echo` | the delayed echo in pure logic: which copy of the ring to write and to show at each frame, when to wait (the body moves no more) and when to follow again, hidden until revealed (its life counted from there), each reveal holding it shown until withdrawn, then a fade-out of 4 frames, dropped when nothing awaits it; a `GHOST_ECHO` line says what each echo did |
| `src/perf` | what a piece of work costs the game thread (runs, mean, longest) and how regularly a fighter's frames come, for `STATS TIME` |
| `src/materials` | J2 study (log only): the game's translucent materials and the overlays it sets on the fighters; each base's path and the textures its instances bind (`SKEL_PARAMS`, `GHOST_PARAMS`: black mist, M0) |
| `src/assets` | black mist, M0: `ghost_base_path`'s materials loaded by path on the game thread (`LoadAsset_Blocking`) and kept loaded (root set); M2: `ghost_texture`'s images imported (`ImportFileAsTexture2D`) and kept loaded |
| `src/mist` | black mist, M2, in pure logic: `ghost_texture`'s file names and patterns, a PNG's size, the flipbook image of a frame, a scroll's offset |
| `src/evade` | J4 core, in pure logic: the evade rule, fed frame by frame with what the player data says of both fighters, gives a verdict (`EVADE` / `NO_EVADE` and why) when the attack's active window ends, and whether an `EVADE` may still come before (`Pending`: the echo waits for it); rollbacks withdraw it. An anticipated verdict comes `evade_ahead` frames before the first active frame (`Anticipation`), the verdict carries it; what both do to the defender's afterimage (`Cue`: shown ahead or at the verdict, taken away when it does not stand). Its `StepWatch` says when a fighter's step begins: that starts the echo; `Distance` and `AngleOff` are the range and the angle off the attacker's facing it measures, and the `STATE` lines show |
| `src/moves` | J3 study (log only, with `log_moves`): whether the player struct leads to the move record being played and its active window, as TKMovesets documents this build; its struct may start elsewhere than ours, so the shift is searched (`MOVE_REC_SHIFT`, `MOVE_REC` lines) |
| `src/recfile`, `src/recorder` | J3 study (with `record`): the recording's file in pure logic (each side's words that changed since its frame before), and the recorder (the game thread copies both player structs and where both fighters are, the watch thread writes the file) |
| `src/state` | the evade rule's fields read where the first recording found them (attack type, hit outcome, sidestep state, active window, position and facing), once per side and frame for every reader (the echo's start, `STATE` lines with `log_state`, the evade rule), each side's latest reading and when both are of the same game frame (`Latest`), and turned into what the rule takes (`ForRule`: cm and degrees in Unreal's world) |
| `src/verdicts` | the evade rule run on the match: a judge for each fighter attacking the other, fed once a game frame with both fighters' readings of it (`state::Latest::Paired`), `EVADE` / `NO_EVADE` lines and their counts (`STATS EVADE`) with `log_evade`, the anticipated verdicts' (`ANTICIPATE`, `ANTICIPATED`, `STATS ANTICIPATE`); what each pass decided of each fighter as the defender (the cues of the other's attacks, an `EVADE` that may still come) goes to the afterimage |
| `src/needs` | the Unreal names the next milestones use, logged at the first match |
| `src/main.cpp` | start-up, match watch, game-thread callback |
| `tests/` | tests run outside the game, listed in `tests/tests.txt` (those of `tests/linux.txt` also run on Linux); `tests/testing.h` holds what they share |
| `tools/check_names.py` | the names of `src/needs` in the game exe on disk |
| `tools/find_names.py` | the names of the game exe that contain some words |
| `tools/find_fields.py` | where a recording's player structs keep the sidestep state, the attack type and the hit outcome (TekkenBot's values), judged against the scene's taps and presses, and where each fighter stands and faces, judged against its root component and the other fighter's direction; a recording is untrusted input: a malformed one is refused (exit code 2) or cut where it stops making sense |
| `tools/find_fields_test.py` | `find_fields.py`'s reader on recordings made by the test, good and malformed (run by `tools/xcheck.sh`) |
| `tools/make_mist.py` | the black mist textures (numpy): a numbered checkerboard and a UV gradient to see how a base reads a texture, the tileable low-frequency mist (`Zanzo_mist.png`: RGB #0B0A10, opacity in the alpha, gamma-encoded), its looping flipbook, previews over dark grey |
| `tools/make_mist_test.py` | the mist tiles, is isotropic and low in frequency, the flipbook loops, `mist/` holds what the defaults make (run by `tools/xcheck.sh` where numpy is installed) |
| `mist/` | the black mist's images as shipped (`make_mist.py`'s defaults, no preview): `build.bat` copies them next to `Zanzo.asi` |
| `tools/xcheck.sh` | the build and the checks without Visual Studio |
| `.clang-format`, `.clang-tidy`, `ruff.toml`, `.editorconfig` | style and analysis settings |

## Licence
MIT. Not affiliated with Bandai Namco, T8VFX or its author.
