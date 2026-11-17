#!/usr/bin/env python3
"""Builds game/Unofficial_Patch_RU: the GOG English Unofficial Patch 11.1 (hard links)
with Psycho-A's Russian text and voice-over from the 11.0 Russian installer on top.

  make_ru.py <innoextract dir with app/> <game dir>

The installer holds several variants per file (innoextract --collisions=rename-all:
name$0, name$1, ...; also name$0asic / name$0lus for Basic/Plus). A file's Russian
variant replaces the English one only when it is safe for 11.1:
  - text (.dlg .txt .res .lst .cfg .vmt) with Cyrillic, whose line count matches the
    11.1 English file (dialogue lines are looked up by number);
  - voice-over (.wav .mp3 .lip .vcd under sound/ or scripts/) that differs from 11.1;
  - anything else only if the installer's English variant equals our 11.1 file
    (so no 11.1 fix is reverted by 11.0 content).
"""
import collections
import os
import re
import shutil
import sys

SRC, GAME = sys.argv[1], sys.argv[2]
EN = os.path.join(GAME, "Unofficial_Patch")
RU = os.path.join(GAME, "Unofficial_Patch_RU")
INST = os.path.join(SRC, "app", "Unofficial_Patch")
TEXT = {".dlg", ".txt", ".res", ".lst", ".cfg", ".vmt", ".py"}
VOICE = {".wav", ".mp3", ".lip", ".vcd"}


def read(p):
    with open(p, "rb") as f:
        return f.read()


def cyrillic(d):
    return sum(1 for c in d if c >= 0xC0) > 8


def lines(d):
    return d.count(b"\n")


# 1. Base: hard links of the English 11.1 patch.
if os.path.exists(RU):
    shutil.rmtree(RU)
for root, dirs, files in os.walk(EN):
    rel = os.path.relpath(root, EN)
    os.makedirs(os.path.join(RU, rel), exist_ok=True)
    for n in files:
        os.link(os.path.join(root, n), os.path.join(RU, rel, n))

# 2. Variants of each installer file.
groups = collections.defaultdict(dict)
for root, _, files in os.walk(INST):
    for n in files:
        m = re.match(r"(.*)\$(\d+)(asic|lus)?$", n)
        base, tag = (m.group(1), (m.group(3) or "") + m.group(2)) if m else (n, "")
        rel = os.path.relpath(os.path.join(root, base), INST)
        groups[rel][tag] = os.path.join(root, n)

stats = collections.Counter()
for rel, variants in groups.items():
    ext = os.path.splitext(rel)[1].lower()
    en_path = os.path.join(EN, rel)
    en = read(en_path) if os.path.exists(en_path) else None
    datas = {t: read(p) for t, p in variants.items()}
    # Plus variants are left out: the GOG patch is the Basic one.
    datas = {t: d for t, d in datas.items() if not t.startswith("lus")} or datas
    inst_en = [d for d in datas.values() if not cyrillic(d)]
    ru = [d for d in datas.values() if cyrillic(d)]
    pick = None
    if ext in TEXT:
        if ru and (en is None or lines(ru[-1]) == lines(en) or ext not in {".dlg"}):
            pick, why = ru[-1], "text"
            if ext == ".py" and not (en is not None and any(d == en for d in inst_en)):
                pick = None  # Python logic from 11.0 on 11.1 code: only if 11.0's English matches
    elif ext in VOICE:
        cand = [d for d in datas.values() if d != en]
        if cand:
            pick, why = cand[-1], "voice"
    else:
        if en is not None and any(d == en for d in inst_en):
            cand = [d for d in datas.values() if d != en]
            if cand:
                pick, why = cand[-1], "same-base"
        elif ext == ".fnt" or "materials/fonts/" in rel.replace(os.sep, "/"):
            # The Cyrillic bitmap fonts (.fnt + page textures, glyphs in the 1252 slots).
            cand = [d for d in datas.values() if d != en]
            if cand:
                pick, why = cand[-1], "font"
        elif en is None and ext in {".tth", ".ttz", ".vtf"} and len(datas) == 1:
            pick, why = next(iter(datas.values())), "new-texture"
    if pick is None or pick == en:
        stats["kept"] += 1
        continue
    dst = os.path.join(RU, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if os.path.exists(dst):
        os.unlink(dst)  # a hard link to the English file: replace, don't write through
    with open(dst, "wb") as f:
        f.write(pick)
    stats[why] += 1
print(dict(stats))
