# Vita3K captures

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
