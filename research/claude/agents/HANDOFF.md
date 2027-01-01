# Handoff: object scaling and unique game frames (2027-01-02, 05:45)

Twelve agents worked for about 13 minutes each and were stopped as the budget ran out. **No speed gain is proven.** Nearly all of their code has never run in the game.
Base of all branches: f8f0e7f (research/claude-arch). Each branch holds its notes in `research/claude/agents/<aNN>.md`: read those before its code.

## Goal and rules from the user
More unique game frames a second on the real Vita; redrawn or repeated pictures do not count. Targets: 80 objects 60, 300: 45-60, 500: 30-60, 1000: 30+
(the 80/300/500 in the user's table are most likely DRAWS from our log; an object is about 3-4 draws). Do not hide visible objects, lower quality or change
game behaviour without asking. Vita3K numbers are never Vita numbers. Do not merge into master by yourself. Keep maps, DLLs, VPKs and logs out of commits: the repository is public.
The engine is Source (2003), not RenderWare; there is no traffic.

## Measured (real Vita, street, `build/present/vita2/log.txt`, local only)
Server 60-84 ms a frame whatever the view, client 6-12, screen about 105. New frames a second: 9-13 at 82-98 draws, 5.7 at 284-319, 3.6 at 470-544.
Vita3K, CITY: a fade distance for static props 529 -> 518 draws; walls hide 7 of 148 things; DrawModel 21.6 ms of 35 ms screen, characters dearest (0.9-4 ms each).

## Branches
| Branch | What is there | State |
|---|---|---|
| opt/a01-profile | BL_GPU_TEST fix (001419d); BL_PHASES profile; scene.py, scaling scenes | compiles / never linked / no output seen |
| opt/a02-submission | map of ShaderAPI functions, next: native 2A0215F0 | research only |
| opt/a03-batching | draws of models that stand still are kept and issued again: BL_PROP_TAPE (d3d9_props.c, bl_studio.c), 2 compares | host test passes, not run in the game |
| opt/a04-culling | tools/hook_guest.sh, CALL_TIME=1 build | linked, no timings |
| opt/a05-occlusion | BL_OCCLUDE_PROVE, BL_LOD_STATS; tools/map_occluders.py fixed: the old .occ files count undrawn area as wall (CITY 20 %, BEACH 12 %) | built, not run; bl_occlude_core.h never compiled |
| opt/a06-neon | sampler; lead: StudioRender cloth 2C0031A0, 2C002D90 | nothing measured |
| opt/a07-entities | call-path tracer, tools/hook_elf.py; one tick a frame, no spiral | eboot packed, not run |
| opt/a08-physics | trace counters BL_PHYS_PROF; native BSP sweep BL_TRACE | linked / only compiled |
| opt/a09-animation | native animation decoding BL_POSE | host test within rounding, not run in the game |
| opt/a10-memory | BL_MEM_STATS; alignment of guest registers; lead: 324 MiB guest heap may be larger than needed | built, not run / not built |
| opt/a11-threads | present no longer waits for repeated pictures; BL_OVERLAP probe | not run |
| opt/a12-gxm | shorter specialised shaders, depth load off | not run |

## Before merging anything
- New code that is ON by default without ever having run: BL_TRACE (a08), BL_POSE (a09), BL_FENCE_WAIT, BL_REPLAY_YIELD, BL_REPLAY_REST (a11), BL_GXM_SPECIALIZE=2,
  BL_GXM_LINK=1, BL_GXM_DEPTH_LOAD=0 (a12), BL_PROP_TAPE (a03). Turn each on only after a run against its old path.
- Occlusion (BL_OCCLUDE) is off by default in research/claude-arch since the flaw a05 found; the branches opt/* still have it on. Make the .occ files again first.
- BL_TRACE means two different things in a07 (profiler) and a08 (collision): rename one.
- a04, a07, a08 and a09 each wrote their own way to replace a guest function at link time: choose one and port the others.
- a01, a05, a11 and a12 all touch runtime/d3d9/d3d9_render_gxm.c; a03 and a11 touch d3d9_render_mt.c.
- Game timings between 05:28 and about 05:45 ran beside up to seven builds: discard them.

## Order proposed
1. Run a07's trace eboot (CITY, BL_TRACE=361:590): the server phase is the largest fixed cost and has no breakdown yet.
2. Test a11 (commands in its note): small, and removes a wait seen in the Vita's log in the heaviest views.
3. a03 and a09: the two that cut the cost per object. Then a12 with a01's chip timing, on the console.
4. One integration branch, one switch at a time, then a console session: the user turns on FTP; the previous eboot and maps must be kept beside the new ones.

## Tools
`build/agents/lab.sh` (copy here: lab.sh) queues builds and game runs: one at a time on this 4-core machine. Worktrees: `build/agents/a01` ... `a12`.
The commands for a build and a run are in `research/claude/present/README.md` and lab.sh's head. Rules the agents had: `build/agents/BRIEF.md` (local).
