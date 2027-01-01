# CPU46 scene experiment

The stable source remains at 830ae91. The architecture reference is c952c99. CPU46 with window measurements is the control. This work introduces no changes to compiler or recompiler sources. The scene builds have separate profiles, SFO IDs and output directories. See [integration](SCENE_INTEGRATION.md), [device instructions](SCENE_DEVICE.md) and [the scene_experiment manifest](optimization-state.json).

## Evidence and scope

The historical control averaged 109.50 ms on BEACH in Vita3K with 86.08 ms in Screen, 23.48 ms inside DrawModel, and 20.99 ms in the server. These categories overlap. The earlier [static prop diagnostic](breakdown.md) removed about 341 draws and differed by 21.55 ms per frame, of which 12.10 ms was in DrawModel. Removing every static prop would change visible content. The new path preserves the engine's object list, pass order, animation, lighting, material proxies and all original draws.

The three engine modules expose selected callbacks through private link aliases. The offline binder checks the CPU46 hashes, preserves section bytes, and never writes a shared object. The first prototype 53b576a exercised both bounding-box visibility and one-bone model preparation. The ARM replay detected a difference at CPU byte 32 on the visibility path. Discard its VPKs for device testing. In d1fd596 the visibility result always comes from the game. Verify mode can count identical box inputs without substituting a result.

The scene layer classifies static objects at the engine's CStaticProp::DrawModel entry 200E7C30. A static IDST flag alone is insufficient. Inside the StudioRender callback the info object must identify this renderable at offset 0x18 and the origin must be at renderable + 8. The offline VSC1 table checks the exact BSP and payload CRCs before indexing. A normalized model name and position select an unambiguous original prop ID. The loader discards leaf metadata after validation. Leaf bounds are hints and cannot replace PVS or frustum decisions.

The active cache stores the output of the full single-bone bind transform for a previously seen static instance at 2C004E10. A hit requires both 48-byte input matrices, live renderable, model header, studio context and buffer addresses to match. It never follows old pointers. Unsupported layouts, aliases, changed inputs and unknown IDs continue through the game. Two matching recomputations are required before the first hit. A mismatch disables reuse. A map generation change clears both tables and prevents reuse of an old map index. There are 512 slots per table. No per-frame heap allocation is needed.

| Build | Text bytes | Data bytes | BSS bytes |
|---|---:|---:|---:|
| device46 | 46,767,192 | 34,844,480 | 4,091,780 |
| scene46b | 46,803,224 | 34,844,480 | 4,311,108 |

The added BSS is 219,328 bytes. Text includes a linker pad. CPU46 already keeps static buffers in GXM pools with retirement and eviction managed by the renderer. The experiment reuses that path and adds no GPU buffers or graphics workers. No physical RAM, VRAM or timing measurements are inferred from the executable sizes.

## Reading the counters

Four rotating frames per 60 use nested timestamps. The inclusive columns include callees. Self columns include unhooked children. Static and server columns are subsets of self time. The scopes cover the interval between presents. Screen phase clocks are one frame earlier and include time outside V_RenderView. Server and stage scopes can be outside Screen. The effects and server_child labels identify observed sites, without assigning an unverified subsystem. Never sum inclusive times. Presentation and queue wait counters can overlap all of these scopes.

| Group | Engine or runtime sites |
|---|---|
| View and frame notifications | 2010E660, 2001C150 |
| World list construction and draw | 2010EE50, 2010EEA0 |
| Brushes, visibility setup and frustum | 2010E8C0, 2010F080, 20078440 |
| Lights, model lighting, translucency | 2010EF60, 200A8230, 200A7DA0, 2010EFB0 |
| Static renderable, bones and shadow | 200E7C30, 200E78F0, 200A6990 |
| Model, studio, transform | 200A6640, bl_studio_DrawModel, 2C004E10 |
| Pass traversal, meshes, material | 2C01A600, 2C01D9F0, 10029C40 |
| Particle manager entries and effect work | 200CEB40, 200CECB0, 200CF760 |
| Encoding | d3d_render_draw and d3d_render_draw_up |
| Server | 200F62B0, 200F7E40, 200F9990 |

Actual GPU execution and separate animation self time remain unavailable. Client and server share mutable simulation state. Animation, particle child creation and proxy evaluation can consume shared state. No parallel guest execution is enabled. The existing render worker remains the sole GXM owner. Additional work distribution needs immutable input snapshots and validated device affinity and CPU availability.

## Tests

The fixed build passed 80 Python checks, the C index and cache invalidation tests, and an ARM replay of 64 frustum cases and 64 matrix cases against the original callbacks linked into the same ELF. The replay compares 128 CPU bytes and 48 output bytes, with the three system memory functions supplied by the harness. It exercised 128 matrix checks and 64 matrix hits. No visibility result was substituted. Both C fixtures also passed AddressSanitizer and UndefinedBehaviorSanitizer. It does not exercise gameplay, all ABI side effects or rendering. Each of the two VPKs passed all 100 payload checks. Kit creation at 125228f checks the replayed ELF hash. No VSC1 files or retail maps are inside the ZIPs.

## Capture status at 61a1736

Two control attempts and the original scene46a verification launch overlapped a compiler starting after the lock was acquired. All three are excluded. The initial prototype reached index initialization with 256 BEACH records before shutdown. The fixed scene46b attempt waited 360 seconds for a quiet host. CPU-intensive compilation persisted and the runner exited before launching Vita3K. There is no new accepted frame breakdown, visual comparison or gameplay result. The host fixtures and ARM replay establish functional evidence only. Keep the hardware controls and experimental packages separate.

Resume via [the checkpoint](../CONTINUE_OPTIMIZATION.md) when the host is free. The first verification must show live coverage of the model path before any new timing claims or further substitutions.
