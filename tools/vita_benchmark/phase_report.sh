#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
set -- traps46_BEACH world48_BEACH traps46_CITY world48_CITY \
    draw48_BEACH_production draw48_BEACH_no_gxm_draws draw48_CITY_production draw48_CITY_no_gxm_draws \
    break46_BEACH_profile_scene break46_BEACH_no_draw_commands break46_BEACH_no_static_props \
    break46_BEACH_no_entities break46_CITY_profile_scene break46_CITY_no_draw_commands
for label in attrib46_BEACH_profile_scene attrib46_CITY_profile_scene; do
    if test -f "build/bench/runs/$label/result.json"; then set -- "$@" "$label"; fi
done
python3 tools/vita_benchmark/breakdown.py "$@"
