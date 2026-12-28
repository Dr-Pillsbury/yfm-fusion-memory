"""What the live tests share: the real game, driven through its control
channel by the SDK's yfm_control.py, with a settings and saves folder of its
own. The player's own folder is never used."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

REPO = Path(__file__).resolve().parents[1]
MOD = REPO / "mod" / "fusion-memory"
RELEASE = Path(os.environ["YFM_RELEASE"]).resolve()      # the folder with memories-pc.exe
SDK = Path(os.environ.get("YFM_SDK", RELEASE / "sdk"))
OUT = Path(os.environ.get("YFM_TEST_OUT", Path(tempfile.gettempdir()) / "fusion-memory-tests"))
sys.path.insert(0, str(SDK / "tools"))
from yfm_control import Game  # noqa: E402



def mods_folder(name: str, *extra: dict, copies: tuple[Path, ...] = ()) -> Path:
    """A mods folder with Fusion Memory, data mods given as manifests, and copies of others."""
    folder = OUT / name / "mods"
    shutil.rmtree(OUT / name, ignore_errors=True)
    shutil.copytree(MOD, folder / MOD.name)
    for manifest in extra:
        (folder / manifest["id"]).mkdir()
        (folder / manifest["id"] / "mod.json").write_text(json.dumps(manifest), encoding="utf-8")
    for source in copies:
        shutil.copytree(source, folder / source.name)
    return folder


def launch(name: str, mods: Path, settings: dict | None = None, **options) -> Game:
    disc = os.environ["YFM_DISC"]
    return Game(RELEASE / "memories-pc.exe", out=OUT / name, mods_dir=mods, settings=settings,
                env={"MEMORIES_DISC": disc, **options.pop("env", {})}, **options)


def duel(game: Game, hand: list[int]) -> None:
    """Into a duel with `hand` as the opening hand."""
    game.goto("duel", opponent=1, deck=hand)
    game.duel_ready(before_deal=lambda g: g.arrange_deck(0, hand))
    dealt = [card["id"] for card in game.duel()[0]["hand"]]
    assert dealt == hand, f"dealt {dealt}, not {hand}"


def raise_cards(game: Game, slots: list[int]) -> None:
    for slot in slots:
        game._hand_to(slot)
        game.press("up", hold=4, after=16)


def lower_all(game: Game, slots: list[int]) -> None:
    for slot in reversed(slots):
        game._hand_to(slot)
        game.press("down", hold=4, after=16)


COLORS = {"check": (48, 224, 72), "cross": (240, 48, 40), "dim check": (27, 126, 40), "dim cross": (135, 27, 22)}


def look(game: Game, name: str, boxes: list[tuple[int, int, int, int]]) -> list[str]:
    """The mark in each box (x0, x1, y0, y1 in the game's 320x240), off the picture."""
    from png import read_png
    width, height, pixels = read_png(game.shot(name + ".png"))
    scale = height / 240
    left = (width - 320 * scale) / 2
    found = []
    for x0, x1, y0, y1 in boxes:
        count = dict.fromkeys(COLORS, 0)
        for y in range(int(y0 * scale), int(y1 * scale)):
            for x in range(int(left + x0 * scale), int(left + x1 * scale)):
                dot = pixels[y][3 * x:3 * x + 3]
                for kind, color in COLORS.items():
                    count[kind] += all(abs(a - b) < 9 for a, b in zip(dot, color))
        best = max(count, key=count.get)
        found.append(best if count[best] >= 6 * scale * scale else "")
    return found


HAND_BOXES = [(slot * 60 + 47, slot * 60 + 59, 140, 160) for slot in range(5)]


def marks(game: Game, name: str) -> list[str]:
    """The top right corner of each hand card."""
    return look(game, name, HAND_BOXES)


def zone_marks(game: Game, name: str) -> list[str]:
    """While a zone is chosen: the first zone's card, then the hand's."""
    return look(game, name, [(42, 58, 54, 72)] + HAND_BOXES)

def expect(what: str, got, want) -> None:
    print(f"{'ok  ' if got == want else 'FAIL'} {what}: {got}" + ("" if got == want else f", wanted {want}"), flush=True)
    if got != want:
        raise SystemExit(1)
