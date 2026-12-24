# Ink: notes

## State (2026-12-23)

Made in one session: a first version, then a round for speed (24.1 to 36.7 pictures a second at 400x240)
and a second size (320x192, 52.7 a second) as a choice after the film. The whole film plays on a PC
(`desktop/`), and it builds for the badge (`build/tanmatsu/application.bin`, about 520 KB, 8 AppFS
pages). The source is at https://github.com/annejan/tanmatsu-ink. Slug `com.annejan.ink`, title "Ink": both are easy to change now (`Makefile`,
`main/main.c`: `TAG`, `DATA_DIR`, and the card's text).

Checked on a PC, on the code as it is now: the film at both sizes and a change of size and back, with the
address and undefined-behaviour sanitizers and with the thread sanitizer: clean. A film after a change
of size is the same, pixel for pixel, as one after a fresh start. The badge's numbers are in "On the
badge" below.

## Free play (2026-12-24)

After the film: `src/play.c` (no badge code), with the keys, pad, mouse and motion sensor in `main/main.c`. The
controls are in the README. Checked on a PC with a script (`desktop/ink play`): address and undefined-behaviour
sanitizers clean, and the film is the same as before, bit for bit, picture and sound. The badge build is
659,600 bytes, 11 AppFS pages.

- On the badge (2026-12-24, `TEST` 1): free play 29 to 37 fps at 400x240 on
  a full tray (lowest with the letters as walls), 47 with little ink, worst picture 37 ms. The film did not
  drop when the USB host started at 3 s; after that 45 KB of internal RAM is free (measured before the mirror,
  comb, words, loop and prints came in). A print took about 6 s to write and did not show in the frame rate.
- Played by hand on the badge (2026-12-24): the picture, the sound and the keys are good. Not reported on yet:
  which way the ink runs when the badge leans or turns (the axes come from tanmatsu-graceloader
  `main/graceloader_imu.h`), how hard a knock must be, and a real pad and mouse.
- `gamepad_numbering()` in `port-kit/` has a rule for 12-button pads that the shared kit does not have yet:
  the next sync removes it.
- `TEST` in `main/main.c` at 1: 6 s of film, 30 s of free play by a script, then the launcher.
- A pull that is the same everywhere does nothing in a closed tray, so tilt works on the ink's weight:
  indigo 1, crimson 0.5, gold -0.6.
- Ink fades by one step of 255 at a time; a smaller step is lost in a byte.
- Small tilts and turns count as none, or the water would never rest and the ink would blur.

## Release 1.1.0 (2026-12-24)

`ink.bin` is the build of `version.txt` 1.1.0 (659600 bytes, 11 AppFS pages): free play, and the night colours
that add up as light. This very binary has not run on the badge. The build before it has the same code and
only another version number: it ran there through the film (36.2 pictures a second) and in free play, by hand.
The app repository still has 1.0.0. `metadata/LICENSE` names the authors of the USB input code, which is in the
binary now.

## Release 1.0.0 (2026-12-23)

`ink.bin` is the build of `version.txt` 1.0.0 (521840 bytes, 8 AppFS pages), and `metadata/` is what the
app repository gets: `metadata.json`, three icons (a picture of the film, 9.5 seconds in, from
`tools/icon.py`) and `LICENSE` with the MIT and the BSD 2-Clause text. The repository's validator
passes. This binary ran on the badge once, to the end: 36.7 pictures a second, no crash. For a next
version: `version.txt`, `version` and `revision` in `metadata/metadata.json`, and `APP_REVISION` in the
`Makefile`.

## On the badge

Now, 2026-12-23 (ELF e81953b7a for 400x240; 320x192 from the build before it, the same code with the
measurement on): the whole film, no crash, no picture replaced by a newer one before it was shown.

| Part | 400x240 fps | Worst ms | Flow ms | All ms | 320x192 fps | Worst ms | Flow ms | All ms |
|---|---|---|---|---|---|---|---|---|
| DROPS | 42.7 | 24.8 | 7.5 | 23.0 | 58.7 | 17.2 | 5.1 | 15.6 |
| JETS | 37.2 | 38.5 | 7.9 | 25.8 | 52.6 | 24.7 | 5.4 | 17.6 |
| STIR | 34.9 | 35.7 | 8.1 | 27.4 | 50.0 | 26.9 | 5.5 | 18.7 |
| BREAK | 36.7 | 28.6 | 7.5 | 26.6 | 53.7 | 19.9 | 5.1 | 17.5 |
| NIGHT | 34.3 | 38.7 | 8.4 | 27.7 | 49.3 | 30.6 | 5.7 | 18.9 |
| TITLE | 34.3 | 34.9 | 7.1 | 28.6 | 52.1 | 22.8 | 4.8 | 18.2 |
| The film | 36.7 | | | | 52.7 | | | |

"Flow" is the water's next speed, on the second core. "All" is the time both cores take for a picture:
the flow and the ink pass together. The film asks for at most 62 pictures a second, which holds DROPS
back at 320x192.

- Ready in 166 ms. Internal RAM: 80 KB free, the largest block 63 KB. AppFS: 8 pages.
- The human watched 320x192 on the badge: "looks good . . but not as good as the higher res". So 400x240
  is what the film plays at, and 320x192 is F2 on the card.
- The human then watched this build at both sizes, the second with F2: "both look good but the higher
  rez does look better and ~35 FPS is great".

### How it got faster

Each line is a whole film at 400x240 on the badge.

| Step | fps |
|---|---|
| The first version: the flow, then the ink pass in two halves; three inks of 16 bits | 24.1 |
| Ink in 6 bytes a pixel; the flow on the second core while both move the ink; the cores share the lines, 8 at a time; four shares in place of three blends | 29.7 |
| Three inks of 10 bits in one word | 31.8 |
| No table of shifts for a line; pixels with the same ink all around are copied | 32.2 |
| A byte for each ink, so that two inks go through one multiplication; 4 pressure sweeps in place of 8; the four pixels of a cell written out | 36.5 |
| The size as a number at run time | 35.7 |
| A copy of the two hot functions for 400x240 alone | 36.7 |

What the measurements said:

- My first reading was wrong. I took the ink pass for a wait on the memory, because it took 33 ms in
  still and in moving water alike. Half the bytes a pixel gained only 2 ms of 31.
- The memory does have a share that two cores cannot split: a copy of 576 KB of PSRAM takes 7.3 ms on
  one core, and 7.1 to 7.7 ms as two halves on both. In still water that is about a third of the pass.
- The rest is the number of instructions a pixel. One core alone takes 24 ms for a picture of still
  water and 31 ms for one that moves a little; in the busy parts of the film it is more. What helped
  was each thing that took instructions away: bytes (9 multiplications a pixel in place of 13), no
  table for a line, no inner loop of four.
- A smaller picture helps the most, because all of the work is per pixel: 36% fewer pixels, 44% more
  pictures a second.

### The first run

2026-12-23 (build of 14:39, ELF 787ce673b): the whole film, no crash. 1447 pictures in 60.1 s:
24.1 a second, and steady (23 to 25; 30 in the last second).

| Part | fps | Worst ms | Flow ms | Ink ms |
|---|---|---|---|---|
| DROPS | 24.6 | 42.3 | 7.6 | 32.7 |
| JETS | 23.8 | 44.8 | 7.8 | 33.2 |
| STIR | 23.5 | 45.2 | 8.2 | 33.1 |
| BREAK | 24.4 | 43.1 | 7.8 | 32.5 |
| NIGHT | 23.2 | 49.7 | 8.5 | 33.1 |
| TITLE | 25.2 | 44.5 | 7.3 | 31.9 |

- Ready in 175 ms. Internal RAM: 115 KB free, the largest block 63 KB. AppFS: 8 pages.
- The picture and the sound on the badge: the human watched this run: "It looks and sounds great".

## What is rough

- A drop is a rounded diamond, not a circle. More pressure sweeps do not change that (3, 4, 5, 8, 16 and
  48 a picture look the same), so it is the grid: speed and pressure are in the same place in a cell, and the
  slope skips a cell. A staggered grid (speed on the cells' edges) would make drops round.
- The ink is soft. Each pixel takes its ink from between four pixels, every picture, and that blurs what
  keeps moving. A steep curve from ink to colour hides some of it. Sharper: look back, then forward again
  and correct (MacCormack), or a cubic in place of a line. Both cost time.
- After 30 seconds most of the tray has ink of all three colours mixed, which is brown on paper. The clear
  drops in the break help. More clear water earlier, or fewer inks at a time, would keep it cleaner.
- The title's letters are plain lines with round ends. The ink next to them smudges a little while the
  rod still stirs.
- The water is not the same twice (see README). A PC run at a fixed rate is the same each time, so that
  is the way to compare two versions of the code.

## Ideas

- The letters as walls from the start, with no ink in them: the title shows as clear paper while the ink
  flows around it.
- The top byte of a pixel's word is not used: room for a fourth ink.
- More speed at 400x240 is hard to find now. Not tried: the flow for every second picture (about 3 ms of
  one core); the paper's map from a small tile and a shade for each cell (96 KB less memory to read).
  Tried on a PC and left out: a table from ink to colour needs too many steps of ink to look right.

## Decisions

- Time between pictures, not fixed steps: the ink pass is most of the work, and two steps for one picture
  would halve the speed. The price: no picture-for-picture comparison between a PC and the badge.
- Speeds in whole numbers of 1/32 pixel a second, rounded towards 0: water comes to rest exactly, and ink
  under water at rest is copied, not blended. So a still picture stays as it is.
- The pressure is kept from one picture to the next, and 4 sweeps a picture are enough then.
- A byte for each ink. 8, 10 and 16 bits look the same side by side on a PC, and with bytes the first
  and the third ink go through one multiplication (16 bits apart in the word).
- The second core works out the water's next speed while both cores move the ink, so the ink moves with
  the speed of the picture before. Nobody sees that, and the flow costs no time of its own.
- Two sizes in one build. The film's places and speeds are in units of 400x240; `fluid.c` scales them.
  The memory is for the full size, and a change of size makes the paper and the title again.
- What comes up in a drop is taken away evenly from the whole tray, or the pressure has no answer in a
  closed tray.
- At night the inks add up as light and then become a screen's value (sRGB), 2026-12-24. Before, they were
  added as values, which gave pale edges where two inks meet and greyish mixes. One ink alone looks the same.
  Paper needs no such step: there the inks multiply, and that comes out the same either way. The price is
  coarser dark tones (10 bits for a sum of light), which the grain hides on a PC. In `ink.bin`
  from 1.1.0. `tools/icon.py` makes its pictures smaller as light too.
- The music is made at half the codec's rate (22050 Hz) in the sound's task; each sample goes out twice,
  the first halfway from the one before.

## Lessons for the skill

- Two cores do not make PSRAM faster: a `memcpy` of 576 KB takes 7.3 ms on one core and 7.1 to 7.7 ms as
  two halves on both (ESP32-P4, 200 MHz hex PSRAM, 256 KB L2 cache). Source: `main/main.c`, `bench()`.
  Badge: yes. Belongs in: `port-game` `references/storage-memory.md`.
- Before a pass over a picture is called a wait on the memory, measure it in still and in moving data,
  on one core and on both, and next to a plain copy of the same bytes. Here the guess "memory" was
  wrong: half the bytes gained 2 ms of 31, and fewer instructions a pixel gained the rest (24.1 to 36.7
  pictures a second). Source: this file, "How it got faster". Badge: yes. Belongs in: `port-game`
  `references/symptoms.md`, the group on a slow frame rate.
- A picture size that is a number at run time cost 2% against one the compiler knows. An always-inline
  function that gets the size from its caller, called once with plain numbers and once with the
  variables, wins it back. Source: `src/fluid.c`, `share()` and `flow()`. Badge: yes. Belongs in:
  `port-game` `references/display.md`.

- A second project can take `port-kit/`, `sdkconfigs/`, `partition_tables/`, `CMakeLists.txt`,
  `dependencies.lock`, `main/idf_component.yml` and `.IDF_PATH` from a sibling as they are; only the
  `Makefile`'s slug and title and `main/` change. Source: this project, from `../one-take-badge`. Badge:
  the build only. Belongs in: `tanmatsu` SKILL.md, "Getting oriented".
