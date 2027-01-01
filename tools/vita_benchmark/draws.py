"""Read 60-frame GXM draw profiles. submit_ms is elapsed CPU call time."""
import argparse
import json
from pathlib import Path

GROUPS = (
    ("dp", "dip", "up", "iup"),
    ("back", "offscreen"),
    ("no_color", "alpha_only", "opaque", "tested", "blended"),
    ("tex_none", "tex_default", "tex_model", "tex_ui", "tex_beam", "tex_world"),
)
FUNNEL = ("pairs", "program", "fixed", "texture", "stream", "uniform", "contiguous")
FIELDS = ("submit_us", "draws", "errors", "tiny", *sum(GROUPS, ()), *FUNNEL)


def _valid(row):
    if row.keys() != set(FIELDS) or row["errors"] or row["tiny"] > row["draws"]:
        return False
    if not row["draws"] and row["submit_us"]:
        return False
    if any(sum(row[key] for key in group) != row["draws"] for group in GROUPS):
        return False
    # A pair requires two indexed submissions. Only a buffered draw can
    # carry the static index address used for the last comparison.
    indexed = row["dip"] + row["iup"]
    if row["pairs"] > max(0, indexed - 1) or row["contiguous"] > row["dip"]:
        return False
    return all(row[a] >= row[b] for a, b in zip(FUNNEL, FUNNEL[1:]))


def summarize(text, start=360, end=600):
    """Mean per frame in (start, end], or None for incomplete or invalid data."""
    if start < 0 or start >= end or start % 60 or end % 60:
        return None
    totals = dict.fromkeys(FIELDS, 0)
    expected = start + 60
    for line in text.splitlines():
        _, marker, payload = line.partition("[drawprofile]")
        if not marker:
            continue
        row = {}
        for token in payload.split():
            key, _, value = token.partition("=")
            if key in row or not value.isascii() or not value.isdecimal() or len(value) > 20:
                return None
            row[key] = int(value)
        frame = row.pop("frame", None)
        if frame is None:
            return None
        if not start < frame <= end:
            continue
        if frame != expected or not _valid(row):
            return None
        expected += 60
        for key in totals:
            totals[key] += row[key]
    if expected != end + 60:
        return None
    frames = end - start
    elapsed = totals.pop("submit_us")
    return dict(submit_ms=round(elapsed / (1000 * frames), 4),
                **{key: round(value / frames, 4) for key, value in totals.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=int, default=360)
    parser.add_argument("--end", type=int, default=600)
    args = parser.parse_args()
    result = summarize(args.log.read_text(errors="replace"), args.start, args.end)
    print(json.dumps(result, indent=2))
    raise SystemExit(result is None)
