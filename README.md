# Ink, on the Tanmatsu

A demo of 60 seconds: coloured ink in a tray of water, moved by the music. The badge computes all of
it while it plays: the water's flow, the ink, the paper and the music. The app has no data files.

- `make install-bin`, then `make run`: put the ready-made `ink.bin` on the badge (BadgeLink).
- `make install`, then `make run`: build it (ESP-IDF v6.0.2) and put it on the badge.
- `make -C desktop`: the same code on a PC. `desktop/ink 40 film.raw` writes the pictures (raw RGB565,
  400x240, 40 a second), `desktop/ink small 40 film.raw` the same at 320x192, `desktop/ink wav ink.wav`
  the music.
- `desktop/ink play 30 play.raw play.pcm`: free play by a script, pictures and sound (16 bits, stereo, 22050 Hz).
- `python3 tools/icon.py`: make the icons in `metadata/` again, from a picture of the film (needs Pillow
  and the PC build).

After the film the tray is yours ("Free play" below). A letter or a space bar goes there at any time. In the
film and in free play Esc shows a card with the pictures a second of each part of the film; the same numbers go to `/sd/ink/log.txt`.
On the card and in the film, F1 plays the film again and F2 plays it at 320x192: less sharp, and half as
fast again. Esc on the card goes to the launcher. The volume keys work (it starts at 40).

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

## Free play

| Control | What it does |
|---|---|
| Letters and digits | Ink at that key's place in the tray, and a note. Hold for more. |
| Tab | What the letters pour: all inks in turn, one of the three, clear water, or words: then the letters write in ink, Backspace washes one away and Enter starts a new line |
| Arrows | Move the rod, which stirs |
| Space bars: left, middle, right | Pour indigo, crimson or gold at the rod |
| Backspace | Pour clear water at the rod |
| Enter | A jet, the way the rod last went |
| Left Alt, right Alt | A whirl at the rod, one way or the other |
| Left Shift, right Shift | Pull a comb through the tray, to the left or to the right |
| Ctrl | The loop: what the letters play comes back every four bars, a little less each time |
| `\` | A print: the picture goes to `/sd/ink/print001.bmp` and on, and takes some ink out of the tray |
| Key left of the 1 (`~`) | Empty the tray |
| Tilt | Indigo and crimson sink, gold floats |
| Turn or shake the badge | The water stays behind; whirls |
| F1 | The film |
| F2, F3, F4, F5 | Night, tilt, music, the letters |
| F6 | The options, then a list of the keys |
| Esc | Back: from the options to the ink, from the ink to the card |

A USB pad, mouse or keyboard goes in the USB-A port. Pad: left stick for the rod, right stick leans the
tray, X, B, Y and A pour indigo, crimson, gold and water, the right trigger is a jet, the left trigger and
left shoulder whirl, the right shoulder is night, Select the music, Start the options, and the sticks'
buttons the letters and an empty tray. Mouse: it moves the rod, its buttons pour, its wheel whirls.

A pad must be a HID (DirectInput) one: an Xbox pad is not. On some pads the buttons sit in other places.

The options: what the keys pour, day or night, four sets of inks, a mirror (off, two sides or four quarters),
tilt (off, from how you hold it now, or real gravity), music, the loop, the letters, how fast ink fades, the
water (honey, calm, wild), whether the tray plays by itself after 25 seconds, the picture's size, and an empty
tray. All but the size and the loop are kept after you leave with Esc.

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
- `src/play.c`: free play and its options.
- `src/synth.c`: the music, eight voices of two sine waves each, drums from noise, and an echo.
- The film's clock is the place the sound plays. The water moves on by the time between two pictures,
  so it is not the same twice, and a slower badge gets the same film with other whirls.

The code is MIT, the build files CC0-1.0; `port-kit/` has its own licences. `metadata/LICENSE` has the
texts of the licences in the binary.
