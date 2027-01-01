# Vita3K captures

Fixed spawn, idle camera, frames 361–600. Entries link to local captures. The 5% regression check compares each row with the first eligible run of the same scene. Settings and workloads can differ. The fastest average alone does not qualify a build for release.

| Map | Run | FPS | 1% low | Mean ms | p95 ms | p99 ms | Worst ms | Draw ms | Flushes | Uniform KiB/frame | Regressions |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| CITY | [city35](../build/bench/runs/city35/screen.png) | 13.83 | 5.60 | 72.31 | 87.58 | 121.48 | 219.43 | 7.16 | 0.00 | 1210.50 | baseline |
| CITY | [city36](../build/bench/runs/city36/screen.png) | 11.90 | 1.55 | 84.01 | 101.09 | 222.47 | 946.05 | 7.54 | 0.00 | 966.75 | fps_avg, fps_1pct_low, p95_ms, p99_ms |
| CITY | [city37c](../build/bench/runs/city37c/screen.png) | 16.56 | 9.75 | 60.38 | 74.95 | 89.70 | 116.39 | 6.19 | 0.00 | 903.00 | none |
| CITY | [city37full](../build/bench/runs/city37full/screen.png) | 13.93 | 9.08 | 71.81 | 90.89 | 99.97 | 123.54 | 6.83 | 0.00 | 981.75 | none |
| BEACH | [beach35](../build/bench/runs/beach35/screen.png) | 9.27 | 7.51 | 107.82 | 117.38 | 125.83 | 142.76 | 24.92 | 240.00 | 2431.50 | baseline |
| BEACH | [beach36](../build/bench/runs/beach36/screen.png) | 9.19 | 7.08 | 108.86 | 128.12 | 138.59 | 144.73 | 11.63 | 0.00 | 1700.50 | fps_1pct_low, p95_ms, p99_ms |
| BEACH | [beach37b](../build/bench/runs/beach37b/screen.png) | 9.74 | 7.86 | 102.65 | 115.33 | 122.56 | 135.00 | 10.78 | 0.00 | 1698.00 | none |
