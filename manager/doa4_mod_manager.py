"""DOA4 Mod Manager: edits the DOA4Mods folder and its doa4lr.ini, drawn with the game's own menu
graphics. Costumes, Alpha and Specular editors with a live preview, stages, GameBanana.

    python manager/doa4_mod_manager.py [--mods DOA4Mods] [--game <game folder>]
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / 'modmanager'))

from app import main  # noqa: E402

if __name__ == '__main__':
    main()
