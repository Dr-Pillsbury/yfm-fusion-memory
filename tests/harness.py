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


def marks(game: Game, name: str) -> list[str]:
    """What stands on the right of each hand card, read off the picture."""
    from png import read_png
    width, height, pixels = read_png(game.shot(name + ".png"))
    scale = height / 240
    left = (width - 320 * scale) / 2
    found = []
    for slot in range(5):
        x0, x1 = (int(left + (slot * 60 + 14 + dx) * scale) for dx in (29, 49))
        y0, y1 = int(140 * scale), int(215 * scale)
        count = {"check": 0, "cross": 0}
        for y in range(y0, y1):
            for x in range(x0, x1):
                r, g, b = pixels[y][3 * x:3 * x + 3]
                if abs(r - 48) < 9 and abs(g - 224) < 9 and abs(b - 72) < 9:
                    count["check"] += 1
                if abs(r - 240) < 9 and abs(g - 48) < 9 and abs(b - 40) < 9:
                    count["cross"] += 1
        best = max(count, key=count.get)
        found.append(best if count[best] >= 6 * scale * scale else "")
    return found


def expect(what: str, got, want) -> None:
    print(f"{'ok  ' if got == want else 'FAIL'} {what}: {got}" + ("" if got == want else f", wanted {want}"), flush=True)
    if got != want:
        raise SystemExit(1)
