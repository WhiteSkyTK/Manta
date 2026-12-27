#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check every game profile, and optionally compare it with a PCSX2 GameIndex.yaml.

    python3 tools/check_profiles.py
    python3 tools/check_profiles.py --gamedb path/to/GameIndex.yaml
"""
import argparse
import json
import pathlib
import sys

import jsonschema

ROOT = pathlib.Path(__file__).resolve().parent.parent / "profiles"

# Our setting name -> (section, name) in GameIndex.yaml
GAMEDB_KEYS = {
    "instant_vu1": ("speedHacks", "instantVU1"),
    "blending_level": ("gsHWFixes", "recommendedBlendingLevel"),
    "round_sprite": ("gsHWFixes", "roundSprite"),
    "auto_flush": ("gsHWFixes", "autoFlush"),
    "cpu_sprite_render_bw": ("gsHWFixes", "cpuSpriteRenderBW"),
    "cpu_sprite_render_level": ("gsHWFixes", "cpuSpriteRenderLevel"),
    "texture_inside_rt": ("gsHWFixes", "textureInsideRT"),
    "half_pixel_offset": ("gsHWFixes", "halfPixelOffset"),
    "native_scaling": ("gsHWFixes", "nativeScaling"),
}


def semantic_errors(profile):
    """Rules that a JSON schema cannot express."""
    errors = []
    crcs = [d["crc"] for d in profile["discs"] if d["crc"]]
    if len(crcs) != len(set(crcs)):
        errors.append("two discs share one CRC")
    ids = [e["id"] for e in profile["experiments"]]
    if len(ids) != len(set(ids)):
        errors.append("two experiments share one id")
    for exp in profile["experiments"]:
        for key, value in exp["set"].items():
            if profile["safe"].get(key) == value:
                errors.append(f"experiment {exp['id']} does not change {key}")
    disc_regions = {d["region"] for d in profile["discs"]}
    for region in profile.get("regions", {}):
        if region not in disc_regions:
            errors.append(f"region {region} has no disc")
    return errors


def gamedb_errors(profile, gamedb):
    errors = []
    for disc in profile["discs"]:
        entry = gamedb.get(disc["serial"])
        if entry is None:
            errors.append(f"{disc['serial']} is not in the game database")
            continue
        ours = {**profile["safe"], **profile.get("regions", {}).get(disc["region"], {})}
        for key, (section, name) in GAMEDB_KEYS.items():
            theirs = entry.get(section, {}).get(name)
            mine = ours.get(key)
            if (None if mine is None else int(mine)) != theirs:
                errors.append(f"{disc['serial']} {key}: profile {mine}, database {theirs}")
    return errors


def main():
    args = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    args.add_argument("--gamedb", type=pathlib.Path)
    opts = args.parse_args()

    gamedb = None
    if opts.gamedb:
        import yaml

        gamedb = yaml.load(opts.gamedb.read_text(encoding="utf-8"), Loader=getattr(yaml, "CSafeLoader", yaml.SafeLoader))

    schema = json.loads((ROOT / "schema.json").read_text(encoding="utf-8"))
    jsonschema.Draft202012Validator.check_schema(schema)
    validator = jsonschema.Draft202012Validator(schema)
    failed = False
    for path in sorted(p for p in ROOT.glob("*.json") if p.name != "schema.json"):
        profile = json.loads(path.read_text(encoding="utf-8"))
        errors = [f"{e.json_path}: {e.message}" for e in validator.iter_errors(profile)]
        if not errors:
            errors = semantic_errors(profile)
            if gamedb is not None:
                errors += gamedb_errors(profile, gamedb)
        failed |= bool(errors)
        print(f"{'FAIL' if errors else 'ok'}  {path.name}")
        for error in errors:
            print(f"      {error}")
    return failed


if __name__ == "__main__":
    sys.exit(main())
