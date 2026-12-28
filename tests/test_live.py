"""Plays the mod in the real game and reads the marks off its pictures.

    set YFM_RELEASE=<folder with memories-pc.exe>
    set YFM_DISC=<your YUGIOH.bin>
    python tests/test_live.py

See README.md, "Tests".
"""
from __future__ import annotations

import os
import shutil
import sys

from harness import OUT, RELEASE, REPO, Game, duel, expect, launch, lower_all, marks, mods_folder, raise_cards
from png import read_png
from yfm_control import MODE

# The disc's own tables: 2 + 8 = 638, 638 + 4 = 571, 8 + 1 is nothing, 310 equips 8.
HAND = [2, 8, 4, 1, 310]
FUSED = 638
data_folder = "user/mod-data/fusion-memory"


def files(name: str) -> list[str]:
    return sorted(p.name for p in (OUT / name / data_folder).glob("*.txt"))


def basics() -> None:
    game = launch("basics", mods_folder("basics"))
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("never tried: no mark", marks(game, "1-untried"), ["", "", "", "", ""])
    lower_all(game, [0, 1])
    game.fuse([0, 1], face_up=True)
    expect("the fusion", game.field()[2].count(FUSED), 1)

    duel(game, HAND)
    raise_cards(game, [0])
    expect("one card raised: no mark", marks(game, "2-one"), ["", "", "", "", ""])
    raise_cards(game, [1])
    expect("worked before: a check on the second card", marks(game, "2-known"), ["", "check", "", "", ""])
    raise_cards(game, [2])
    expect("a third card not tried yet", marks(game, "2-third"), ["", "check", "", "", ""])
    lower_all(game, [0, 1, 2])
    expect("lowered: gone", marks(game, "2-lowered"), ["", "", "", "", ""])
    raise_cards(game, [1, 0])
    expect("the other order was never tried", marks(game, "2-reversed"), ["", "", "", "", ""])
    lower_all(game, [1, 0])
    game.fuse([1, 3], face_up=True)     # nothing comes of it

    duel(game, HAND)
    raise_cards(game, [1, 3])
    expect("failed before: a cross", marks(game, "3-failed"), ["", "", "", "cross", ""])
    lower_all(game, [1, 3])
    game.fuse([0, 1, 2], face_up=True)

    duel(game, HAND)
    raise_cards(game, [0, 1, 2])
    expect("a chain of three", marks(game, "4-chain"), ["", "check", "check", "", ""])
    lower_all(game, [0, 1, 2])
    game.fuse([1, 4], face_up=True)

    duel(game, HAND)
    raise_cards(game, [1, 4])
    expect("an equip that took", marks(game, "5-equip"), ["", "", "", "", "check"])
    game.save("known.state")
    game.press("triangle", hold=4, after=60)
    game.shot("6-viewer.png")
    game.quit()


def new_game(game: Game) -> None:
    """Title, NEW GAME, a name, and on to the story."""
    game.press_until(lambda g: g.resident("password"), ["start", "cross"], every=40, timeout=4000, what="the name entry")
    game.press_until(lambda g: g.player_name(), "cross", every=20, what="a letter of the name")
    game.press("start")
    game.press_until(lambda g: g.mode() == MODE["campaign"], "cross", every=40, timeout=4000, what="the story")


def save(game: Game, name: str) -> None:
    """Into slot 1, at the save prompt the credits open with. The game restarts
    when it leaves the credits: quit after this."""
    path = OUT / name / "user/saves/slot01.sav"
    before = path.read_bytes() if path.exists() else None
    game.goto("credits")
    game.step(120)
    # Over a save of the same playthrough the menu offers "overwrite" first.
    game.press_until(lambda g: path.exists() and path.read_bytes() != before, "cross", every=60, timeout=1500,
                     what="the save")
    game.step(60)


def menu_is_open(game: Game) -> bool:
    """The title's menu, with NEW GAME lit green."""
    width, height, rows = read_png(game.shot("title.png"))
    scale = height / 240
    dots = ((int(y * scale), int(width / 2 + x * scale)) for y in range(40, 60) for x in range(-45, 45))
    lit = sum(g > 170 and r < 140 and b < 170 for r, g, b in (rows[y][3 * x:3 * x + 3] for y, x in dots))
    return lit > 200


def load(game: Game, name: str) -> None:
    """LOAD on the title, then slot 1."""
    code = (OUT / name / "user/saves/slot01.sav").read_bytes()[0x534:0x538]
    if game.u8("gMain_bActiveModeState"):
        game.goto("title")
        game.step(60)
        game.poke("gDuel_awPlayerDeck", b"\0\0\0\0", 0x334)   # so that the load is seen below
    for _ in range(20):
        if menu_is_open(game):
            break
        game.press("start", after=90)
    else:
        raise TimeoutError("the title's menu did not open")
    game.press("down", after=40)
    game.press("cross", after=60)
    game.press_until(lambda g: g.peek("gDuel_awPlayerDeck", 4, 0x334) == code, "cross", every=90, timeout=900,
                     what="the load")
    game.step(120)

def saves() -> None:
    name = "saves"
    mods = mods_folder(name)
    game = launch(name, mods)
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    new_game(game)
    first = game.peek("gDuel_awPlayerDeck", 4, 0x334)
    duel(game, HAND)
    game.fuse([0, 1], face_up=True)
    save(game, name)
    expect("a save writes its memory", [f[:5] for f in files(name)], ["dueli", "save-"])
    game.quit()     # leaving the credits restarts the game

    game = launch(name, mods)
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    load(game, name)
    expect("the save is loaded", game.peek("gDuel_awPlayerDeck", 4, 0x334), first)
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("remembered after a restart", marks(game, "1-loaded"), ["", "check", "", "", ""])
    lower_all(game, [0, 1])
    game.fuse([1, 3], face_up=True)     # not saved
    load(game, name)
    duel(game, HAND)
    raise_cards(game, [1, 3])
    expect("what was not saved is not", marks(game, "1-unsaved"), ["", "", "", "", ""])
    lower_all(game, [1, 3])

    game.goto("title")
    game.step(120)
    new_game(game)
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("a new game knows nothing", marks(game, "2-new-game"), ["", "", "", "", ""])
    lower_all(game, [0, 1])
    game.fuse([1, 3], face_up=True)
    load(game, name)
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("the first save still does", marks(game, "3-back"), ["", "check", "", "", ""])
    lower_all(game, [0, 1])
    raise_cards(game, [1, 3])
    expect("and has nothing of the other game's", marks(game, "3-apart"), ["", "", "", "", ""])
    lower_all(game, [1, 3])
    game.fuse([1, 3], face_up=True)
    save(game, name)
    sizes = sorted(p.stat().st_size > 0 for p in (OUT / name / data_folder).glob("save-*.txt"))
    expect("saved over: the old save's file is emptied", sizes, [False, True])
    game.quit()


def states() -> None:
    """Save states carry the memory they were made with."""
    game = launch("states", mods_folder("states"))
    duel(game, HAND)
    game.save("before.state")
    game.fuse([0, 1], face_up=True)
    duel(game, HAND)
    game.save("after.state")
    game.load("before.state")
    raise_cards(game, [0, 1])
    expect("a state from before", marks(game, "1-before"), ["", "", "", "", ""])
    game.load("after.state")
    raise_cards(game, [0, 1])
    expect("a state from after", marks(game, "2-after"), ["", "check", "", "", ""])
    game.quit()


def fusion_mods() -> None:
    """Data mods: the same pair, with and without a mod that changes it."""
    changed = {"id": "new-fusions", "name": "New fusions", "version": "1", "enabled": True,
               "cards": [{"id": "dragon", "copy": 1, "name": "Test Dragon"}],
               "fusions": [{"with": [2, 8], "result": "new-fusions:dragon:1"}, {"with": [1, 8], "result": 4}]}
    other = {"id": "aaa-cards", "name": "Other cards", "version": "1", "enabled": True,
             "cards": [{"id": f"card{i}", "copy": 3, "name": f"Other {i}"} for i in range(3)]}
    name = "fusion-mods"
    game = launch(name, mods_folder(name))
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    new_game(game)
    duel(game, HAND)
    game.fuse([0, 1], face_up=True)
    duel(game, HAND)
    game.fuse([1, 3], face_up=True)
    save(game, name)
    game.quit()

    def again(label: str, *extra: dict) -> Game:
        shutil.rmtree(OUT / name / "mods")
        user = OUT / name / "user"
        shutil.move(user, OUT / "kept-user")
        mods = mods_folder(name, *extra)
        shutil.move(OUT / "kept-user", user)
        game = launch(name, mods)
        game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
        load(game, name)
        duel(game, HAND)
        return game

    game = again("with", changed)
    raise_cards(game, [0, 1])
    expect("the mod changed it: not known yet", marks(game, "1-changed"), ["", "", "", "", ""])
    lower_all(game, [0, 1])
    raise_cards(game, [1, 3])
    expect("a failure the mod made a fusion: no cross", marks(game, "1-added"), ["", "", "", "", ""])
    lower_all(game, [1, 3])
    game.fuse([0, 1], face_up=True)
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("learned under the mod", marks(game, "2-learned"), ["", "check", "", "", ""])
    lower_all(game, [0, 1])
    save(game, name)
    game.quit()
    kept = "".join(p.read_text() for p in (OUT / name / data_folder).glob("save-*.txt"))
    expect("a mod's card is kept by identity", "2 8 fusion=new-fusions:dragon:1 fusion=new-fusions:dragon:1" in kept, True)

    game = again("renumbered", other, changed)
    raise_cards(game, [0, 1])
    expect("and found under another number", marks(game, "3-renumbered"), ["", "check", "", "", ""])
    game.quit()

    game = again("without")
    raise_cards(game, [0, 1])
    expect("without the mod: as learned before", marks(game, "4-check"), ["", "check", "", "", ""])
    lower_all(game, [0, 1])
    raise_cards(game, [1, 3])
    expect("the old failure too", marks(game, "4-cross"), ["", "", "", "cross", ""])
    game.quit()


def code_mod() -> None:
    """A fusion a code mod grants through the FUSION event."""
    game = launch("code-mod", mods_folder("code-mod", copies=(REPO / "tests/code-fusions",)))
    duel(game, HAND)
    game.fuse([1, 3], face_up=True)
    expect("the code mod's fusion", game.field()[2].count(4), 1)
    duel(game, HAND)
    raise_cards(game, [1, 3])
    expect("what happened counts, not the tables", marks(game, "1-code"), ["", "", "", "check", ""])
    game.quit()


def refused() -> None:
    """FM: ReFused (YFM_REFUSED: its unpacked folder) taken up in the middle of
    a playthrough, with the release's own mods on, at 4x and widescreen."""
    source = os.environ.get("YFM_REFUSED")
    if not source:
        print("skip: YFM_REFUSED is not set")
        return
    name, shipped = "refused", RELEASE / "mods"
    game = launch(name, mods_folder(name))
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    new_game(game)
    duel(game, HAND)
    game.fuse([0, 1], face_up=True)
    expect("the disc's fusion", game.field()[2].count(FUSED), 1)
    save(game, name)
    game.quit()

    shutil.copytree(source, OUT / name / "mods/fm-refused")
    for folder in ("3d-monsters", "hand-camera", "assets-hd", "yamyi-mods", "ai-hard-mode"):
        if (shipped / folder).is_dir():
            shutil.copytree(shipped / folder, OUT / name / "mods" / folder)
    game = launch(name, OUT / name / "mods", {"mod.fm-refused": 1, "mod.yamyi-mods": 1, "mod.ai-hard-mode": 1,
                                              "internal_scale": 4, "aspect": 2, "fusion_helper": 1})
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    load(game, name)
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("ReFused changed it: not known yet", marks(game, "1-refused"), ["", "", "", "", ""])
    lower_all(game, [0, 1])
    game.fuse([0, 1], face_up=True)
    result = max(card or 0 for card in game.field()[2])
    expect("ReFused's own result", result not in (0, FUSED), True)
    duel(game, HAND)
    game.fuse([1, 2], face_up=True)     # ReFused takes 8 + 4 away
    duel(game, HAND)
    raise_cards(game, [0, 1])
    expect("learned under ReFused", marks(game, "2-check"), ["", "check", "", "", ""])
    lower_all(game, [0, 1])
    raise_cards(game, [1, 2])
    expect("and its failure", marks(game, "2-cross"), ["", "", "cross", "", ""])
    game.quit()


TESTS = {test.__name__: test for test in (basics, saves, states, fusion_mods, code_mod, refused)}
if __name__ == "__main__":
    for chosen in sys.argv[1:] or TESTS:
        print(f"-- {chosen}", flush=True)
        TESTS[chosen]()
    print("passed")