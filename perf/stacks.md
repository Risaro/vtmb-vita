# Sampled function times in Vita3K

Each estimate uses all ticks on its lane, including uncovered samples. These are elapsed times on the instrumented build. Probe overhead, waits and uninstrumented children affect self time. The two lanes overlap. Inclusive times count a recursive symbol once per sample. A tail transfer ends the caller. Only sampled functions are ranked.

Guest coverage includes engine, StudioRender, MaterialSystem and shaderapidx9. Native coverage is limited to the runtime files selected in tools/build_runtime.sh. These figures cannot partition the uninstrumented CPU46 frame.

## lanes46_BEACH_call_tree

Measured 174.52 ms per instrumented frame and 911.6 draws over 180 frames.

### Game thread

Resolved 100.00% of 25491 ticks. Empty 0, unstable 0, overflow 0, unmatched returns 12, mismatches 0.

| Guest symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `loc_200CC960` | 2147 | 14.699 | 28.090 |
| `loc_10029C40` | 827 | 5.662 | 30.616 |
| `loc_2010E660` | 797 | 5.456 | 108.321 |
| `loc_200CE380` | 599 | 4.101 | 4.560 |
| `loc_200305E0` | 566 | 3.875 | 3.875 |
| `loc_200F7E40` | 518 | 3.546 | 6.846 |
| `loc_200CF760` | 450 | 3.081 | 6.579 |
| `loc_2001C150` | 402 | 2.752 | 34.471 |
| `loc_200A6640` | 379 | 2.595 | 58.624 |
| `loc_20078440` | 349 | 2.389 | 4.827 |
| `loc_200CEEF0` | 299 | 2.047 | 2.047 |
| `loc_20030AA0` | 292 | 1.999 | 7.147 |
| `loc_2016455A` | 267 | 1.828 | 3.800 |
| `loc_20163EFC` | 252 | 1.725 | 1.725 |
| `loc_20030D70` | 210 | 1.438 | 8.585 |
| `loc_2A0215F0` | 210 | 1.438 | 3.587 |
| `loc_20042330` | 207 | 1.417 | 2.115 |
| `loc_2000F310` | 201 | 1.376 | 3.492 |
| `loc_200F9990` | 192 | 1.314 | 11.515 |
| `loc_200CDE50` | 165 | 1.130 | 1.369 |

| Native symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `x86_rep_movsd` | 878 | 6.011 | 6.011 |
| `send_state` | 319 | 2.184 | 3.184 |
| `kick` | 307 | 2.102 | 2.102 |
| `consts` | 280 | 1.917 | 2.170 |
| `bl_engine_CacheCheck` | 254 | 1.739 | 2.054 |
| `bl_studio_DrawModel` | 205 | 1.403 | 46.212 |
| `bl_IDirectSoundBuffer_GetCurrentPosition_c` | 200 | 1.369 | 1.376 |
| `call` | 193 | 1.321 | 4.464 |
| `d3d_render_draw` | 167 | 1.143 | 6.702 |
| `value` | 147 | 1.006 | 2.211 |
| `node` | 137 | 0.938 | 3.293 |
| `hold` | 133 | 0.911 | 2.225 |
| `bl_engine_PackEntity` | 125 | 0.856 | 7.271 |
| `bl_x87_frndint` | 113 | 0.774 | 0.774 |
| `bl_com_trace_c` | 111 | 0.760 | 0.760 |
| `d3d_touch` | 109 | 0.746 | 0.746 |
| `x86_rep_stosd` | 95 | 0.650 | 0.650 |
| `bl_crt_sqrt_c` | 90 | 0.616 | 0.972 |
| `obj_of` | 90 | 0.616 | 0.616 |
| `x86_repe_cmpsb` | 73 | 0.500 | 0.500 |

### Render thread

Resolved 9.84% of 25491 ticks. Empty 22983, unstable 0, overflow 0, unmatched returns 6, mismatches 0.

| Native symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `setup` | 1059 | 7.250 | 10.913 |
| `run` | 270 | 1.848 | 16.951 |
| `gxm_render_draw` | 215 | 1.472 | 14.617 |
| `uniform` | 191 | 1.308 | 1.308 |
| `draw` | 151 | 1.034 | 12.001 |
| `measure_draw` | 52 | 0.356 | 0.356 |
| `submit_texture` | 52 | 0.356 | 0.356 |
| `apply_state` | 48 | 0.329 | 0.335 |
| `vertex_program` | 39 | 0.267 | 0.267 |
| `consume` | 32 | 0.219 | 17.170 |
| `bind_texture` | 29 | 0.199 | 0.555 |
| `touch_buffer` | 28 | 0.192 | 0.288 |
| `be_draw` | 27 | 0.185 | 14.870 |
| `texture_ready` | 25 | 0.171 | 0.253 |
| `d3d_shader_info_of` | 23 | 0.157 | 0.377 |
| `prim` | 23 | 0.157 | 0.157 |
| `scratch` | 23 | 0.157 | 0.157 |
| `ensure_buffer` | 21 | 0.144 | 0.431 |
| `d3d_vertex_elements` | 21 | 0.144 | 0.144 |
| `at` | 17 | 0.116 | 0.116 |

## lanes46_CITY_call_tree

Measured 120.24 ms per instrumented frame and 461.7 draws over 180 frames.

### Game thread

Resolved 99.99% of 18099 ticks. Empty 1, unstable 0, overflow 0, unmatched returns 12, mismatches 0.

| Guest symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `loc_200F7E40` | 1406 | 9.340 | 21.770 |
| `loc_2010E660` | 665 | 4.418 | 64.679 |
| `loc_2001C150` | 492 | 3.268 | 11.519 |
| `loc_10029C40` | 437 | 2.903 | 16.063 |
| `loc_200A6640` | 353 | 2.345 | 35.541 |
| `loc_2C002D90` | 322 | 2.139 | 2.139 |
| `loc_2016455A` | 316 | 2.099 | 4.856 |
| `loc_2C0031A0` | 292 | 1.940 | 2.850 |
| `loc_20042330` | 286 | 1.900 | 2.657 |
| `loc_200416F0` | 233 | 1.548 | 4.976 |
| `loc_2000F310` | 229 | 1.521 | 4.179 |
| `loc_200F72A0` | 217 | 1.442 | 8.557 |
| `loc_200775A0` | 204 | 1.355 | 1.814 |
| `loc_200305E0` | 194 | 1.289 | 1.289 |
| `loc_2A0215F0` | 137 | 0.910 | 2.385 |
| `loc_2016AC55` | 134 | 0.890 | 2.059 |
| `loc_200F9990` | 131 | 0.870 | 2.305 |
| `loc_20080F60` | 129 | 0.857 | 1.269 |
| `loc_2C00D4B0` | 124 | 0.824 | 0.824 |
| `loc_20041EB0` | 111 | 0.737 | 5.560 |

| Native symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `queue_report` | 575 | 3.820 | 3.820 |
| `bl_engine_CacheCheck` | 300 | 1.993 | 2.431 |
| `x86_rep_movsd` | 251 | 1.667 | 1.667 |
| `bl_IDirectSoundBuffer_GetCurrentPosition_c` | 223 | 1.481 | 1.481 |
| `send_state` | 183 | 1.216 | 1.462 |
| `bl_x87_frndint` | 182 | 1.209 | 1.209 |
| `call` | 170 | 1.129 | 4.723 |
| `consts` | 139 | 0.923 | 1.030 |
| `value` | 121 | 0.804 | 1.867 |
| `kick` | 116 | 0.771 | 0.771 |
| `d3d_render_draw` | 112 | 0.744 | 3.222 |
| `bl_k32_ReadFile_c` | 103 | 0.684 | 1.109 |
| `node` | 102 | 0.678 | 2.637 |
| `bl_engine_PackEntity` | 98 | 0.651 | 6.896 |
| `bl_studio_DrawModel` | 92 | 0.611 | 28.599 |
| `x86_rep_stosd` | 76 | 0.505 | 0.505 |
| `bulk_read` | 64 | 0.425 | 0.425 |
| `hold` | 59 | 0.392 | 0.897 |
| `obj_of` | 47 | 0.312 | 0.312 |
| `d3d_touch` | 45 | 0.299 | 0.299 |

### Render thread

Resolved 10.50% of 18099 ticks. Empty 16198, unstable 0, overflow 0, unmatched returns 4, mismatches 0.

| Native symbol | Self ticks | Self ms/frame | Inclusive ms/frame |
|---|---:|---:|---:|
| `gxm_render_present` | 574 | 3.813 | 3.860 |
| `setup` | 530 | 3.521 | 5.640 |
| `run` | 136 | 0.903 | 12.536 |
| `gxm_render_draw` | 114 | 0.757 | 7.500 |
| `uniform` | 83 | 0.551 | 0.551 |
| `draw` | 77 | 0.512 | 6.205 |
| `shader_from_cg` | 60 | 0.399 | 0.412 |
| `measure_draw` | 28 | 0.186 | 0.186 |
| `submit_texture` | 25 | 0.166 | 0.166 |
| `apply_state` | 25 | 0.166 | 0.166 |
| `bind_texture` | 22 | 0.146 | 0.312 |
| `be_draw` | 21 | 0.140 | 7.686 |
| `vertex_program` | 17 | 0.113 | 0.113 |
| `texture_ready` | 16 | 0.106 | 0.179 |
| `consume` | 14 | 0.093 | 12.629 |
| `prim` | 14 | 0.093 | 0.093 |
| `ensure_buffer` | 12 | 0.080 | 0.193 |
| `d3d_shader_info_of` | 11 | 0.073 | 0.080 |
| `begin` | 10 | 0.066 | 0.086 |
| `touch_buffer` | 9 | 0.060 | 0.106 |
