# Vita3K diagnostics

These workload changes and instrumented runs are excluded from production rankings.
Times are elapsed milliseconds per frame over 240 frames. A dash means unavailable.
The AC screen requires at least three mains samples and at least 2500 MHz at every sampled core. Brief throttling can escape detection.

| Run | AC screen | Frame | p95 | Draws | Draw callbacks | Present |
|---|---|---:|---:|---:|---:|---:|
| traps46_BEACH | True | 106.68 | 117.40 | 911.9 | 11.49 | 0.10 |
| world48_BEACH | True | 47.09 | 69.76 | 177.6 | 2.01 | 0.12 |
| traps46_CITY | True | 64.28 | 80.45 | 462.8 | 6.39 | 0.06 |
| world48_CITY | True | 41.87 | 62.74 | 168.7 | 1.95 | 0.05 |
| draw48_BEACH_production | True | 102.32 | 111.63 | 912.7 | 10.81 | 0.08 |
| draw48_BEACH_no_gxm_draws | True | 103.06 | 114.62 | 0.0 | 0.00 | 0.10 |
| draw48_CITY_production | True | 68.91 | 84.09 | 459.5 | 6.26 | 0.06 |
| draw48_CITY_no_gxm_draws | True | 63.65 | 78.55 | 0.0 | 0.00 | 0.08 |
| break46_BEACH_profile_scene | True | 109.94 | 122.53 | 911.8 | 13.49 | 0.07 |
| break46_BEACH_no_draw_commands | True | 97.58 | 106.68 | 0.0 | 0.00 | 0.03 |
| break46_BEACH_no_static_props | True | 88.39 | 100.16 | 571.1 | 8.06 | 0.08 |
| break46_BEACH_no_entities | True | 45.48 | 55.93 | 177.6 | 2.32 | 0.06 |
| break46_CITY_profile_scene | True | 69.14 | 85.45 | 459.8 | 7.08 | 0.06 |
| break46_CITY_no_draw_commands | True | 60.65 | 77.39 | 0.0 | 0.00 | 0.04 |
| attrib46_BEACH_profile_scene | True | 108.42 | 117.83 | 912.8 | 12.80 | 0.06 |

| Diagnostic contrast | Frame difference (ms) | Difference (%) | Draws removed |
|---|---:|---:|---:|
| traps46_BEACH vs world48_BEACH | 59.59 | 55.86 | 734.3 |
| traps46_CITY vs world48_CITY | 22.41 | 34.87 | 294.2 |
| draw48_BEACH_production vs draw48_BEACH_no_gxm_draws | -0.74 | -0.72 | 912.7 |
| draw48_CITY_production vs draw48_CITY_no_gxm_draws | 5.27 | 7.64 | 459.5 |
| break46_BEACH_profile_scene vs break46_BEACH_no_draw_commands | 12.36 | 11.24 | 911.8 |
| break46_BEACH_profile_scene vs break46_BEACH_no_static_props | 21.55 | 19.60 | 340.8 |
| break46_BEACH_profile_scene vs break46_BEACH_no_entities | 64.45 | 58.63 | 734.2 |
| break46_CITY_profile_scene vs break46_CITY_no_draw_commands | 8.49 | 12.28 | 459.8 |

## Elapsed times within each thread

Engine phases use frames 360–599 because Present precedes the end of screen processing. Queue and model counters use frames 361–600. DrawModel and command encoding overlap screen time and can overlap one another. The render thread runs concurrently. GXM time measures the API call inside the draw callback. Image and mesh timers cover change handlers. A zero mesh timer does not exclude geometry copies inside draws.

| Run | Server | Client | Screen | Rest | DrawModel | Encode | State decode | Draw decode | GXM | Image | Mesh |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| break46_BEACH_profile_scene | 20.827 | 1.657 | 86.566 | 0.811 | 23.913 | 4.881 | 1.450 | 0.637 | 1.040 | 0.092 | 0.000 |
| break46_BEACH_no_draw_commands | 17.213 | 2.214 | 77.495 | 0.580 | 19.186 | 0.000 | 0.005 | 0.000 | 0.000 | 0.055 | 0.000 |
| break46_BEACH_no_static_props | 18.183 | 1.252 | 68.150 | 0.739 | 11.815 | 3.159 | 0.871 | 0.398 | 0.619 | 0.075 | 0.000 |
| break46_BEACH_no_entities | 13.199 | 1.204 | 30.475 | 0.598 | 0.000 | 0.843 | 0.196 | 0.158 | 0.181 | 0.000 | 0.000 |
| break46_CITY_profile_scene | 23.884 | 1.339 | 42.937 | 0.933 | 14.937 | 2.292 | 0.740 | 0.333 | 0.549 | 0.090 | 0.000 |
| break46_CITY_no_draw_commands | 21.109 | 1.222 | 37.393 | 0.995 | 12.057 | 0.000 | 0.007 | 0.000 | 0.000 | 0.035 | 0.000 |
| attrib46_BEACH_profile_scene | 20.880 | 1.287 | 85.367 | 0.828 | 23.693 | 4.782 | 1.441 | 0.625 | 1.015 | 0.054 | 0.000 |

The JSON includes nested compatibility counts. Each successive condition narrows the previous set. A matching pair still requires hazard and visibility checks. A model flag or sampler name alone cannot identify a Source pass.

## BEACH draw differences

The entity switch also suppresses static props. The second row therefore starts with static props already disabled. These differences include effects and workload interactions. They do not measure exclusive CPU time or runtime gains.

| Change | DrawModel | Draws | Opaque | Alpha test | Blended | Frame (ms) | DrawModel (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|
| static_toggle | 183.0 | 340.78 | 320.78 | 11.00 | 9.00 | 21.55 | 12.10 |
| remaining_entity_effects | 52.0 | 393.46 | 272.55 | 9.00 | 111.91 | 42.91 | 11.81 |

## attrib46_BEACH_profile_scene producer attribution

DrawModel issued 589.03 of 904.89 producer draw entries per frame. The other 315.86 entries came from outside DrawModel. Replaying a captured HUD can add GXM draws without a new producer entry.

The three most frequently submitted models in each 60-frame window were logged. Counts below are lower bounds.

| Model | Model calls/frame | Producer draws/frame |
|---|---:|---:|
| `character/npc/common/Cop_Variant/Regular_Cop/Regular_Cop.mdl` | 5.00 | 105.00 |
| `scenery/furniture/arcade/rampage.mdl` | 7.00 | 49.00 |
| `scenery/furniture/lightc/lightc.mdl` | 6.00 | 42.00 |
