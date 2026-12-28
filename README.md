# Fusion Memory

A mod for Yu-Gi-Oh! Forbidden Memories Re-Decomp (PC) that remembers the card
combinations you have tried.

Raise a combination again and a small mark shows on the card, opposite its
number:

- **green check**: it worked last time
- **red X**: nothing came of it
- **no mark**: you have never tried it

## How it behaves

- A mark is about one step: the second card's says what putting it on the
  first gave, the third card's what putting it on that result gave, and so on.
  After a step you have not tried, the later cards show nothing.
- Order counts. 1 then 2 and 2 then 1 are remembered separately.
- Once a combination has worked, it stays a check.
- An equip card that applies is a check; one that does not is an X.
- Only your own plays against the CPU are remembered.
- The memory belongs to a save. It is written when you save the game, so
  quitting without saving loses what you learned since. A new game starts with
  nothing.

## Other mods

It works from what happened in the duel, so it needs no list of fusions and
follows mods that change them, such as
[FM: ReFused](https://github.com/wegotclass/Yu-Gi-Oh-Forbidden-Memories-ReFused).
If a mod changes a combination, what you learned about the old one is hidden
until you try the new one, and comes back when the mod is turned off. Cards
added by mods are remembered too.

One limit: if a mod decides fusions in its own code instead of the fusion
tables, turning that mod on or off may leave an outdated mark until you play
the combination again. A check stays even then.

## Install

Copy the `mod/fusion-memory` folder into the game's `mods` folder and start the
game. It is on by default and can be turned off in the Mods menu.

Made with, and tested on, v0.3.1-preview.4 for Windows. Objects for 64-bit
Windows and Android are included but have not been run.

## Build

With the SDK that comes with the game:

    sdk\build-mod.bat path\to\mod\fusion-memory

`memory.c` holds the records and their file; `fusion_memory.c` reads the duel,
draws the marks and follows the saves.

## Tests

The tests play the real game with a settings and saves folder of their own, and
read the marks off its pictures. They need Python 3 and your own disc image.

    set YFM_RELEASE=<folder with memories-pc.exe>
    set YFM_DISC=<your YUGIOH.bin>
    sdk\build-mod.bat tests\code-fusions --target i386
    python tests\test_live.py [basics saves states fusion_mods code_mod refused]

`YFM_SDK` names an SDK elsewhere, `YFM_TEST_OUT` where the pictures go, and
`YFM_REFUSED` an unpacked copy of FM: ReFused for the `refused` test.
