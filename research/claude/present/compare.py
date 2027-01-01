"""compare.py <dir with warp_<frame>_<name>.raw> [out.png]: how far pictures between frames are from the game's own next frame."""
import sys, glob, re, os
import numpy as np
d = sys.argv[1]
def load(f, n): return np.fromfile(f"{d}/warp_{f}_{n}.raw", np.uint8).reshape(544, 960, 4)[..., :3].astype(float)
tot, sheet = {}, []
for f in sorted({int(re.search(r"warp_(\d+)_", p)[1]) for p in glob.glob(d + "/warp_*_real.raw")}):
    real = load(f, "real"); row = []
    for n in ("old", "predicted", "known"):
        if not os.path.exists(f"{d}/warp_{f}_{n}.raw"): continue
        p = load(f, n); e = (p - real)[90:400, 110:850]  # without the interface
        row.append(f"{n} {np.sqrt((e ** 2).mean()):6.2f}"); tot.setdefault(n, []).append(np.sqrt((e ** 2).mean()))
    print(f, " ".join(row)); sheet.append(f)
print("mean rms error:", {k: round(float(np.mean(v)), 2) for k, v in tot.items()})
if len(sys.argv) > 2:
    from PIL import Image
    Image.fromarray(np.vstack([np.hstack([load(f, n) for n in ("old", "predicted", "known", "real")]) for f in sheet[1:8:3]]).astype(np.uint8)).resize((1920, 816)).save(sys.argv[2])
