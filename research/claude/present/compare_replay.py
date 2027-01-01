"""compare_replay.py <dir> [out.png]: the scene drawn again (BL_REPLAY) at the two frames it lies between must be those frames."""
import sys, glob, re
import numpy as np
d = sys.argv[1]
def load(f, n): return np.fromfile(f"{d}/warp_{f}_{n}.raw", np.uint8).reshape(544, 960, 4)[..., :3].astype(float)
fs = sorted({int(re.search(r"warp_(\d+)_", p)[1]) for p in glob.glob(d + "/warp_*_replay1.raw")})
def rms(a, b): return np.sqrt(((a - b) ** 2).mean())
for f in fs:
    old, real, r0, rh, r1 = (load(f, n) for n in ("old", "real", "replay0", "replayh", "replay1"))
    print(f"{f}: frames apart {rms(old, real):5.2f}; again at 1 {rms(r1, real):5.2f}, at 0 {rms(r0, old):5.2f}; pixels off at 0 {100 * (abs(r0 - old).max(2) > 24).mean():.1f}%; half way to old {rms(rh, old):5.2f} to new {rms(rh, real):5.2f}")
if len(sys.argv) > 2:
    from PIL import Image
    Image.fromarray(np.vstack([np.hstack([load(f, n) for n in ("old", "replay0", "replayh", "replay1", "real")]) for f in fs[1::3]]).astype(np.uint8)).resize((2400, 272 * len(fs[1::3]))).save(sys.argv[2])
