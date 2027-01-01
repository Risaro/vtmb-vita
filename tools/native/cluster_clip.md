# Brush clipping experiment

The BEACH game-thread profile at `build/bench/runs/beachprof/hotspots.json`
contains 28,212 samples. The generated engine IR and matching ARM listing
show a call chain from BSP traversal through leaf tests to a swept brush test.

| Marker | Samples | Work |
|---|---:|---|
| loc_20030D70 | 305 | Walk BSP nodes and split the sweep |
| loc_20030AA0 | 390 | Visit leaf brushes, mark visits, filter contents |
| loc_200305E0 | 993 | Clip against brush side planes and update hit data |

These markers include any uninstrumented work under them. They do not measure
the cost of the six planes alone. The traversal already has an axial path.
The brush clipper still does up to three ordered double dot products per
plane with intermediate single precision rounding. The first six sides of
every brush in both benchmark maps have exact axis normals in the order
-X, +X, -Y, +Y, -Z, +Z.

Run `sh tests/cluster_clip.sh` with VitaSDK and the local patched maps.
Set `MAPS` to an alternate maps directory. The checked BSP hashes match the
RU Vita3K seed. The test uses synthetic point and box sweeps near each brush,
compares miss decisions with the scalar six-plane formula, then times eight
sweeps per brush over 16 repetitions. Each invocation averages four timings
with alternating execution order. The table shows medians of three invocations.

| Scene | Brushes | Comparisons | Mismatches | Prefix bytes | Scalar host ns | Axial host ns |
|---|---:|---:|---:|---:|---:|---:|
| CITY | 4381 | 560768 | 0 | 122668 | 54.64 | 24.12 |
| BEACH | 1147 | 146816 | 0 | 32116 | 53.13 | 23.20 |

The VitaSDK Cortex-A9 object uses 404 bytes for the scalar predicate and
156 for the specialized predicate. Address and undefined behavior sanitizer
runs passed. Timings exclude preparation, subsequent planes, and guest
state handling. The normal build remains unchanged.

For an integration experiment validate the actual in-memory planes after
loading, including the bevel flags. Cache only immutable map brushes, budget
28 bytes per brush plus validity tracking, and discard on map unload.
Use the normal path on allocation failure, invalid geometry, non-finite
queries or unsupported floating-point modes. Invoke after the existing
visit and contents checks. A true result proves both endpoints outside one
plane. For any other result run the original clipper to preserve contact,
entry fraction, and start-solid behavior. Before activation shadow the
decision against real traces, preserve the clip counter and verify guest
registers, stack, x87 state and EFLAGS across the call boundary. Measure
real miss rates and the extra work on possible hits before integration.
