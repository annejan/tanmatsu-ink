# Ink: notes

## State (2026-12-23)

A first version, made in one session. The whole film plays on a PC (`desktop/`), and it builds for the
badge (`build/tanmatsu/application.bin`, about 500 KB, 8 AppFS pages). The source is at
https://github.com/annejan/tanmatsu-ink. Slug `com.annejan.ink`, title "Ink": both are easy to change now (`Makefile`,
`main/main.c`: `TAG`, `DATA_DIR`, and the card's text).

Checked on a PC: the film and the music with the address and undefined-behaviour sanitizers, and the
two-core ink pass with the thread sanitizer: clean. The badge's numbers are in "On the badge" below.

## On the badge

First run, 2026-12-23 (build of 14:39, ELF 787ce673b): the whole film, no crash. 1447 pictures in 60.1 s:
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
- The ink pass takes 33 ms with one drop in still water and 33 ms with all of it in motion. So the cost
  is not the arithmetic. My reading, not measured apart: it is the memory. A picture reads and writes
  about 2.8 MB of PSRAM (8 bytes of ink a pixel in, 8 out, the paper's map, the picture), and both cores
  share that bus.
- So what should help: fewer bytes a pixel (three inks of 10 bits in one 32-bit word halves the ink's
  share), a smaller picture (320x192 as in Fold and Shatter's tube: 36% less), and the flow (8 ms, one
  core, internal RAM) at the same time as the ink pass and not before it.
- The picture and the sound on the badge: the human watched this run: "It looks and sounds great".

## What is rough

- A drop is a rounded diamond, not a circle. More pressure sweeps do not change that (4, 8, 16 and 48 a
  picture look the same), so it is the grid: speed and pressure are in the same place in a cell, and the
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
- Tilt: the BSP has a driver for the BMI270. After the film, the ink could move as the badge is tilted.
  Not tried on the badge.
- A fourth number is kept for each pixel and not used: room for a fourth ink.
- Speed, if the badge needs it: skip lines and blocks where the water is at rest and there is no ink;
  the pressure on both cores; the ink's colour only where ink or shift changed.
- App repository: `metadata.json`, icons (see `../one-take-badge/metadata` and `tools/icon.py`).

## Decisions

- Time between pictures, not fixed steps: the ink pass is most of the work, and two steps for one picture
  would halve the speed. The price: no picture-for-picture comparison between a PC and the badge.
- Speeds in whole numbers of 1/32 pixel a second, rounded towards 0: water comes to rest exactly, and ink
  under water at rest is copied, not blended. So a still picture stays as it is.
- The pressure is kept from one picture to the next, and 8 sweeps a picture are enough then.
- What comes up in a drop is taken away evenly from the whole tray, or the pressure has no answer in a
  closed tray.
- The music is made at half the codec's rate (22050 Hz) in the sound's task; each sample goes out twice,
  the first halfway from the one before.

## Lessons for the skill

- A second project can take `port-kit/`, `sdkconfigs/`, `partition_tables/`, `CMakeLists.txt`,
  `dependencies.lock`, `main/idf_component.yml` and `.IDF_PATH` from a sibling as they are; only the
  `Makefile`'s slug and title and `main/` change. Source: this project, from `../one-take-badge`. Badge:
  the build only. Belongs in: `tanmatsu` SKILL.md, "Getting oriented".
