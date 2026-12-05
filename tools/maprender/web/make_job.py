"""Writes web/job.json: the room renderer's settings, as render.py hands them to Blender (crop lists, stages,
variants, which rooms are drawn) plus the room -> map file table. Only our own data, nothing from the disc.

    py -3 tools/maprender/web/make_job.py
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), '..'))
import render  # noqa: E402
import stages  # noqa: E402
from rooms import rendered_rooms  # noqa: E402
from spmfiles import map_files  # noqa: E402


def icon_job():
    """What the icon step draws: each item's picture number in wicon.tpl (from the item table in main.dol and
    wicon.bin: numbers only), the item drawn from the save block, and the items with icons of our own."""
    import struct
    import checks
    from dolasm import Dol
    dol = Dol(os.path.join(checks.DISC, 'sys', 'main.dol'))
    icon_bin = open(os.path.join(checks.DISC, 'files', 'wicon.bin'), 'rb').read()
    records = struct.unpack_from(f'>{struct.unpack_from(">H", icon_bin, 0)[0]}H', icon_bin, 2)
    items = []
    for _, entries in checks.TRACKER_GRID:
        for item, *_ in entries:
            items += list(item) if isinstance(item, tuple) else [item]
    items += checks.ICON_ITEMS
    textures, own = {}, {checks.THRONE_KEY: 'own/' + os.path.basename(checks.THRONE_KEY_PNG)}
    own.update({str(k): 'own/' + os.path.basename(v) for k, v in checks.OWN_ICONS.items()})
    for item in dict.fromkeys(items):
        if str(item) in own or item == checks.SAVE_BLOCK_ITEM:
            continue
        if item >= checks.HEART_ITEM_FIRST:
            icon = checks.ICON_PURE_HEART_FIRST + item - checks.HEART_ITEM_FIRST
        else:
            icon = struct.unpack('>h', dol.read(checks.ITEM_DATA_TABLE + item * checks.ITEM_DATA_SIZE + 4, 2))[0]
        textures[str(item)] = struct.unpack_from('>H', icon_bin, records[icon] + 8)[0]  # its first frame's picture
    return {'textures': textures, 'save_block': str(checks.SAVE_BLOCK_ITEM), 'own': own}


def own_icon_files():
    """{bundle path: source} for the icons of our own (assets/icons, the project's art)."""
    import checks
    return {'own/' + os.path.basename(p): p for p in [checks.THRONE_KEY_PNG, *checks.OWN_ICONS.values()]}


def boss_job():
    """The boss pictures (bosses.py): {name, model, hide} each, and how the put-together ones are built."""
    import bosses
    return {'pictures': [{'name': n, 'model': m, 'hide': list(h)} for n, m, h in sorted(set(bosses.MODELS.values()))],
            'dragon_body': bosses.DRAGON_BODY, 'super_dimentio': bosses.SUPER_DIMENTIO_PARTS,
            'size': bosses.PICTURE_SIZE}


def main():
    sys.argv = sys.argv[:1]
    import argparse
    defaults = {}
    real_parse = argparse.ArgumentParser.parse_args
    argparse.ArgumentParser.parse_args = lambda self, *a, **k: defaults.update(vars(real_parse(self, []))) or (_ for _ in ()).throw(SystemExit)
    try:
        render.main()  # only to read its option defaults
    except SystemExit:
        pass
    finally:
        argparse.ArgumentParser.parse_args = real_parse
    job = {k: defaults[k] for k in ('pitch', 'yaw', 'ppu', 'max_px', 'crop_below_floor', 'floor_margin', 'crop_above',
                                    'crop_top', 'top_margin', 'keep_outlines', 'cut_ceilings', 'cut_ceilings_in',
                                    'as_drawn', 'indoor_pitch')}
    job.update(variants=stages.variants(), force=stages.force_parts(), rooms=rendered_rooms(), map_files=map_files(),
               bg_tile=render.BG_TILE, bg_screen=render.BG_SCREEN, bg_stretch=render.BG_STRETCH,
               bg_band_screen=render.BG_BAND_SCREEN, bg_band_eye=render.BG_BAND_EYE, bg_brightness=render.BG_BRIGHTNESS)
    job.update(icons=icon_job(), bosses=boss_job())
    json.dump(job, open(os.path.join(HERE, 'job.json'), 'w'), indent=1)
    print(f"{len(job['rooms'])} rooms, {len(job['variants'])} stage images")


if __name__ == '__main__':
    main()
