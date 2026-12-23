# Ink, on the Tanmatsu

A demo of 60 seconds: coloured ink in a tray of water, moved by the music. The badge computes all of
it while it plays: the water's flow, the ink, the paper and the music. The app has no data files.

- `make install-bin`, then `make run`: put the ready-made `ink.bin` on the badge (BadgeLink).
- `make install`, then `make run`: build it (ESP-IDF v6.0.2) and put it on the badge.
- `make -C desktop`: the same code on a PC. `desktop/ink 40 film.raw` writes the pictures (raw RGB565,
  400x240, 40 a second), `desktop/ink small 40 film.raw` the same at 320x192, `desktop/ink wav ink.wav`
  the music.
- `python3 tools/icon.py`: make the icons in `metadata/` again, from a picture of the film (needs Pillow
  and the PC build).

After the film a card shows the pictures a second of each part; the same numbers go to
`/sd/ink/log.txt`. F1 plays the film again. F2 plays it again at 320x192: less sharp, and half as fast
again. The volume keys work (it starts at 40), Esc goes to the launcher.

On the badge the film runs at about 37 pictures a second at 400x240 and about 53 at 320x192 (`NOTES.md`
has the numbers).

## The film

Six parts of four bars, at 96 beats a minute:

| Time | Part | What happens |
|---|---|---|
| 0 s | Drops | Ink and clear water come up in the middle in turn and push each other out into rings. |
| 10 s | Jets | Ink shoots in from the left and the right on each beat; gold drops between. |
| 20 s | Stir | A rod draws a figure of eight and leaves a thin line of ink. |
| 30 s | Break | Clear water opens three holes; in the last bar all of it starts to turn. |
| 40 s | Night | The paper goes black and the ink glows. Drops, jets from the corners, the rod goes round. |
| 50 s | Title | Paper again. The letters are walls in the water, and the ink settles into them. |

## How it works

- `src/fluid.c`: the water's speed is on a grid of 100x60 cells, in whole numbers ("stable fluids": carry
  the speed along, keep the whirls up, take the squeeze away with a pressure). The ink has the picture's
  own size, 400x240, a byte for each of the three inks. Each pixel looks back along the flow for its ink,
  and its colour is made in the same pass, on both cores. The second core first works out the water's
  next speed, so the ink moves with the speed of the picture before.
- A drop is a place where new liquid comes up. That pushes all that is there outwards, which is how
  marbled paper gets its rings.
- The colour comes from tables that are made for each picture: on paper each ink takes light away, at
  night each ink gives light. The same ink, another table.
- `src/ink.c`: the score (what happens at each eighth note), the colours and the title's letters.
- `src/synth.c`: the music, eight voices of two sine waves each, drums from noise, and an echo.
- The film's clock is the place the sound plays. The water moves on by the time between two pictures,
  so it is not the same twice, and a slower badge gets the same film with other whirls.

The code is MIT, the build files CC0-1.0; `port-kit/` has its own licences. `metadata/LICENSE` has the
texts of the licences in the binary.
