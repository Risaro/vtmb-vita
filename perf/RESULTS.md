# Vita3K captures

See [the execution architecture experiments](ARCHITECTURE.md) and [the GameOS benchmark instructions](DEVICE.md) for the current hardware testing branch.

See [the CPU46 engine trials](ENGINE.md) for whole-frame comparisons, memory peaks and rejected experiments.

Fixed spawn, idle camera, frames 361–600. Entries link to local captures. The 5% regression check compares each row with the first eligible run of the same scene. Settings and workloads can differ. The fastest average alone does not qualify a build for release.

| Map | Run | FPS | 1% low | Mean ms | p95 ms | p99 ms | Worst ms | Draw ms | Flushes | Uniform KiB/frame | Queue KiB/frame | Staging saved KiB/frame | Regressions |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| CITY | [city35](../build/bench/runs/city35/screen.png) | 13.83 | 5.60 | 72.31 | 87.58 | 121.48 | 219.43 | 7.16 | 0.00 | 1210.50 | – | – | baseline |
| CITY | [city36](../build/bench/runs/city36/screen.png) | 11.90 | 1.55 | 84.01 | 101.09 | 222.47 | 946.05 | 7.54 | 0.00 | 966.75 | 593.27 | – | fps_avg, fps_1pct_low, p95_ms, p99_ms |
| CITY | [city37c](../build/bench/runs/city37c/screen.png) | 16.56 | 9.75 | 60.38 | 74.95 | 89.70 | 116.39 | 6.19 | 0.00 | 903.00 | 491.84 | – | none |
| CITY | [city37full](../build/bench/runs/city37full/screen.png) | 13.93 | 9.08 | 71.81 | 90.89 | 99.97 | 123.54 | 6.83 | 0.00 | 981.75 | 564.03 | – | none |
| CITY | [city38](../build/bench/runs/city38/screen.png) | 16.25 | 8.35 | 61.53 | 77.31 | 85.85 | 176.63 | 6.55 | 0.00 | 922.50 | 526.89 | – | none |
| CITY | [city39](../build/bench/runs/city39/screen.png) | 15.91 | 8.17 | 62.84 | 82.11 | 99.09 | 167.00 | 6.32 | 0.00 | 918.75 | 502.67 | – | none |
| BEACH | [beach35](../build/bench/runs/beach35/screen.png) | 9.27 | 7.51 | 107.82 | 117.38 | 125.83 | 142.76 | 24.92 | 240.00 | 2431.50 | – | – | baseline |
| BEACH | [beach36](../build/bench/runs/beach36/screen.png) | 9.19 | 7.08 | 108.86 | 128.12 | 138.59 | 144.73 | 11.63 | 0.00 | 1700.50 | 1359.46 | – | fps_1pct_low, p95_ms, p99_ms |
| BEACH | [beach37b](../build/bench/runs/beach37b/screen.png) | 9.74 | 7.86 | 102.65 | 115.33 | 122.56 | 135.00 | 10.78 | 0.00 | 1698.00 | 1242.92 | – | none |
| BEACH | [beach37full](../build/bench/runs/beach37full/screen.png) | 9.49 | 8.42 | 105.42 | 114.32 | 118.19 | 119.44 | 11.81 | 0.00 | 1700.50 | 1350.18 | – | none |
| BEACH | [beach38](../build/bench/runs/beach38/screen.png) | 9.27 | 7.94 | 107.84 | 118.12 | 125.14 | 127.21 | 11.55 | 0.00 | 1700.50 | 1363.86 | – | none |
| BEACH | [beach39](../build/bench/runs/beach39/screen.png) | 9.88 | 6.59 | 101.23 | 110.30 | 138.31 | 170.48 | 10.47 | 0.00 | 1698.00 | 1227.81 | – | fps_1pct_low, p99_ms |
| BEACH | [beach39repeat](../build/bench/runs/beach39repeat/screen.png) | 9.88 | 8.14 | 101.26 | 111.54 | 118.82 | 130.69 | 10.72 | 0.00 | 1698.00 | 1262.83 | – | none |
| CITY | [CITY_trig01_control](../build/bench/runs/CITY_trig01_control/screen.png) | 16.03 | 8.22 | 62.40 | 79.04 | 110.39 | 134.35 | 6.51 | 0.00 | 943.00 | 538.34 | – | none |
| CITY | [CITY_trig01_paired](../build/bench/runs/CITY_trig01_paired/screen.png) | 15.10 | 9.07 | 66.22 | 83.60 | 107.61 | 111.89 | 6.65 | 0.00 | 932.25 | 530.94 | – | none |
| BEACH | [BEACH_trig01_control](../build/bench/runs/BEACH_trig01_control/screen.png) | 9.52 | 5.99 | 104.99 | 114.18 | 120.51 | 204.50 | 11.84 | 0.00 | 1700.50 | 1350.72 | – | fps_1pct_low |
| BEACH | [BEACH_trig01_paired](../build/bench/runs/BEACH_trig01_paired/screen.png) | 9.41 | 7.69 | 106.26 | 116.89 | 127.60 | 134.20 | 11.82 | 0.00 | 1700.50 | 1368.67 | – | none |
| BEACH | [beach40](../build/bench/runs/beach40/screen.png) | 9.56 | 7.17 | 104.61 | 115.17 | 130.33 | 151.09 | 11.92 | 0.00 | 1700.50 | 1250.56 | – | none |
| BEACH | [beach41](../build/bench/runs/beach41/screen.png) | 9.66 | 8.05 | 103.52 | 115.76 | 121.61 | 125.74 | 11.04 | 0.00 | 1700.50 | 1267.18 | 1838.51 | none |
| CITY | [city40ac](../build/bench/runs/city40ac/screen.png) | 13.63 | 4.41 | 73.39 | 93.76 | 131.44 | 386.12 | 8.79 | 0.00 | 936.50 | 513.99 | – | fps_1pct_low, p95_ms, p99_ms |
| CITY | [city41](../build/bench/runs/city41/screen.png) | 14.69 | 8.12 | 68.07 | 86.26 | 113.52 | 142.50 | 6.61 | 0.00 | 939.00 | 473.93 | 1020.65 | none |
| CITY | [city42](../build/bench/runs/city42/screen.png) | 15.17 | 9.02 | 65.92 | 83.66 | 102.01 | 121.33 | 6.62 | 0.00 | 921.25 | 467.45 | 1002.98 | none |
| BEACH | [beach42](../build/bench/runs/beach42/screen.png) | 8.62 | 1.47 | 116.02 | 119.55 | 143.37 | 1755.19 | 19.36 | 0.00 | 1700.25 | 1241.76 | 1838.33 | fps_avg, fps_1pct_low, p99_ms |
| CITY | [city43](../build/bench/runs/city43/screen.png) | 15.17 | 9.89 | 65.91 | 83.89 | 94.84 | 110.88 | 6.57 | 0.00 | 936.25 | 475.32 | 1017.86 | none |
| CITY | [city44](../build/bench/runs/city44/screen.png) | 15.44 | 9.91 | 64.78 | 80.07 | 91.05 | 107.83 | 6.36 | 0.00 | 928.00 | 471.02 | 1009.91 | none |
| BEACH | [beach44](../build/bench/runs/beach44/screen.png) | 9.38 | 7.56 | 106.65 | 114.82 | 121.08 | 146.80 | 11.86 | 0.00 | 1700.50 | 1263.88 | 1838.43 | none |
| BEACH | [beach43](../build/bench/runs/beach43/screen.png) | 9.23 | 8.07 | 108.34 | 117.70 | 122.35 | 126.25 | 11.93 | 0.00 | 1700.50 | 1276.32 | 1839.12 | none |
| BEACH | [visit45_BEACH_64](../build/bench/runs/visit45_BEACH_64/screen.png) | 9.37 | 8.09 | 106.78 | 118.01 | 122.39 | 125.04 | 11.45 | 0.00 | 1700.50 | 1247.75 | 1838.46 | none |
| BEACH | [visit45_BEACH_512](../build/bench/runs/visit45_BEACH_512/screen.png) | 9.40 | 7.48 | 106.39 | 118.11 | 132.29 | 135.59 | 11.99 | 0.00 | 1700.50 | 1256.43 | 1838.48 | p99_ms |
| CITY | [visit45_CITY_512](../build/bench/runs/visit45_CITY_512/screen.png) | 14.37 | 9.71 | 69.58 | 88.57 | 95.83 | 116.75 | 6.60 | 0.00 | 984.00 | 499.74 | 1065.31 | none |
| CITY | [visit45_CITY_64](../build/bench/runs/visit45_CITY_64/screen.png) | 14.90 | 9.95 | 67.10 | 84.62 | 97.37 | 106.35 | 6.23 | 0.00 | 889.00 | 485.85 | 971.15 | none |
| CITY | [traps46_CITY](../build/bench/runs/traps46_CITY/screen.png) | 15.56 | 9.98 | 64.28 | 80.45 | 96.69 | 102.50 | 6.39 | 0.00 | 924.00 | 468.59 | 1005.54 | none |
| BEACH | [traps46_BEACH](../build/bench/runs/traps46_BEACH/screen.png) | 9.37 | 8.28 | 106.68 | 117.40 | 120.36 | 121.63 | 11.49 | 0.00 | 1700.50 | 1261.68 | 1838.45 | none |
| BEACH | [paging47_BEACH](../build/bench/runs/paging47_BEACH/screen.png) | 9.20 | 8.16 | 108.73 | 119.21 | 122.41 | 122.83 | 11.52 | 0.00 | 1700.25 | 1224.32 | 1838.42 | none |
| CITY | [paging47_CITY](../build/bench/runs/paging47_CITY/screen.png) | 15.33 | 9.20 | 65.25 | 82.47 | 94.56 | 116.29 | 6.43 | 0.00 | 928.00 | 470.28 | 1009.48 | none |
| BEACH | [recheck47_BEACH](../build/bench/runs/recheck47_BEACH/screen.png) | 9.11 | 8.14 | 109.73 | 120.42 | 122.48 | 123.19 | 11.83 | 0.00 | 1700.50 | 1273.53 | 1838.43 | none |
| CITY | [reverse47_CITY](../build/bench/runs/reverse47_CITY/screen.png) | 14.99 | 9.58 | 66.71 | 85.14 | 94.53 | 118.95 | 6.45 | 0.00 | 934.75 | 472.48 | 1016.50 | none |
| CITY | [reverse46_CITY](../build/bench/runs/reverse46_CITY/screen.png) | 13.43 | 8.58 | 74.45 | 94.89 | 101.87 | 140.93 | 6.88 | 0.00 | 979.75 | 507.74 | 1060.78 | p95_ms |

## Linux host during capture

Snapshots use the last logged frame batch. Changes in power or clock speed can invalidate a timing comparison. Missing entries have no samples.

| Run | AC throughout samples | Samples | Min MHz | Median MHz | Max MHz |
|---|---|---:|---:|---:|---:|
| city40ac | yes | 9 | 2700 | 2800 | 2894 |
| city41 | yes | 8 | 2725 | 2800 | 2875 |
| city42 | yes | 8 | 2765 | 2800 | 2825 |
| beach42 | yes | 14 | 900 | 2800 | 2871 |
| rain42full | yes | 11 | 2700 | 2700 | 2806 |
| rain42half | yes | 10 | 2700 | 2801 | 2860 |
| city43 | yes | 8 | 2700 | 2800 | 2836 |
| city44 | yes | 7 | 2700 | 2800 | 2870 |
| beach44 | yes | 13 | 2700 | 2800 | 2869 |
| beach43 | yes | 13 | 2700 | 2800 | 2873 |
| visit45_BEACH_64 | yes | 13 | 2700 | 2800 | 2873 |
| visit45_BEACH_512 | yes | 13 | 2700 | 2800 | 2869 |
| visit45_CITY_512 | yes | 9 | 2700 | 2800 | 2879 |
| visit45_CITY_64 | yes | 8 | 2700 | 2800 | 2873 |
| traps46_CITY | yes | 7 | 2700 | 2800 | 2870 |
| traps46_BEACH | yes | 13 | 2700 | 2816 | 2978 |
| pack45_packed_full | yes | 13 | 2700 | 2800 | 2878 |
| pack45_packed_half | no | 11 | 2320 | 2600 | 2871 |
| paging47_BEACH | no | 13 | 2400 | 2500 | 2800 |
| paging47_CITY | yes | 8 | 2700 | 2800 | 2857 |
| scale47 | yes | 13 | 2700 | 2800 | 2895 |
| recheck47_BEACH | yes | 13 | 2700 | 2735 | 2883 |
| reverse47_CITY | yes | 8 | 2700 | 2800 | 2893 |
| reverse46_CITY | yes | 9 | 2800 | 2800 | 2848 |

## Geometry paging

Elapsed time starts at the first logged map read and ends at camera activation. It includes other work during loading. Search counts include the loading phase.

| Run | Read to camera (ms) | Evictions | Restores | Backed KiB | List visits avoided |
|---|---:|---:|---:|---:|---:|
| visit45_CITY_512 | 44299 | 1525 | 202 | 22647 | – |
| visit45_CITY_64 | 43905 | 1525 | 185 | 22647 | – |
| traps46_CITY | 42012 | 1525 | 202 | 22647 | – |
| paging47_CITY | 42187 | 1525 | 202 | 22647 | 1162050 |
| reverse47_CITY | 42070 | 1525 | 202 | 22647 | 1162050 |
| reverse46_CITY | 42214 | 1525 | 202 | 22647 | – |

## Model cache and draw timing

Checks and locks are per frame on the game thread. The longest draw can occur outside the worst frame. Shader IDs are local to each capture. Submission durations include waits. GPU execution time is unavailable.

| Run | Slots | Checks | Locks | Worst frame | Draw total there (ms) | Longest draw frame | Draw ms | VS/PS |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| visit45_BEACH_64 | 64 | 2811.9 | 295.4 | 363 | 10.850 | 413 | 5.437 | 1132/1290 |
| visit45_BEACH_512 | 512 | 2710.8 | 153.5 | 382 | 77.729 | 382 | 68.387 | 7035/7197 |
| visit45_CITY_512 | 512 | 3443.5 | 150.8 | 460 | 6.764 | 399 | 4.816 | 1216/1299 |
| visit45_CITY_64 | 64 | 3285.0 | 334.0 | 462 | 8.817 | 484 | 4.126 | 825/1433 |
| traps46_CITY | 64 | 3195.0 | 337.4 | 468 | 6.533 | 382 | 4.626 | 1260/1299 |
| traps46_BEACH | 64 | 2780.0 | 323.8 | 541 | 18.588 | 541 | 4.354 | 1128/1299 |
| paging47_BEACH | 64 | 2719.9 | 285.1 | 419 | 12.150 | 459 | 3.984 | 1128/1299 |
| paging47_CITY | 64 | 3231.7 | 348.6 | 463 | 6.440 | 426 | 6.113 | 1176/1299 |
| recheck47_BEACH | 64 | 2777.3 | 290.1 | 598 | 12.037 | 559 | 4.416 | 1414/6426 |
| reverse47_CITY | 64 | 3249.2 | 338.8 | 478 | 7.049 | 495 | 5.214 | 1166/1299 |
| reverse46_CITY | 64 | 3678.1 | 343.1 | 447 | 7.766 | 372 | 3.876 | 1260/1299 |
