# From static recompilation to a native Vita game: porting a PSP RenderWare title to the PS Vita

*A technical write-up of an unofficial fan port of Silent Hill: Origins (PSP) to the PlayStation Vita. Written during the project; this revision covers the journey up to 15 December 2026. The work is ongoing. Rendering now goes through our own Vita RenderWare driver ("VRW", section 7); the game logic still runs as recompiled code.*

*Audience: people who port PSP games to the Vita with recompilation or HLE: homebrew developers, reverse engineers, recompiler authors. All numbers are device measurements from the project's logs unless they are marked "estimate". "ms" means milliseconds per frame unless stated otherwise.*

*Legal note up front: this is an unofficial, non-commercial fan project. It has no affiliation with the rights holder. This document contains no game code, no decompiled function bodies, no assets, no game text and no data tables. Game functions are described by their role, not their address. See section 10.*

---

## Contents

1. Overview
2. Architecture of the hybrid port
3. Performance work, in order
4. Mistakes and dead ends
5. The method that works
6. The native renderer (F1): design, and why it was replaced
7. The VRW driver and the road to a release (Nov 13 – Dec 15)
8. Rules for your own port
9. Workflow notes (AI-assisted development)
10. Legal and distribution
11. Appendix: a short glossary of our internal names

---

## 1. Overview

### 1.1 The game and the target

- **Source:** the PSP release of the game, a third-person survival horror title on the RenderWare 3.7 engine. The engine has a vendor layer on top: its own archive format, particle system and RW plugins. We target the North American UMD release (ULUS10285) only.
- **Target:** PS Vita, running as a normal homebrew application. It uses GXM directly at 2x the PSP resolution (960x544 instead of 480x272), with sound, movies and the full game flow.
- **Rules set early:**
  - The image must be at least as good as the PSP original at 2x. Lower internal resolution is never a shipping option.
  - The game must eventually run as Vita code, not as an emulated PSP.

### 1.2 Starting point

The port starts from **psprecomp**, a static MIPS-to-C recompiler for PSP executables by **sp00nznet**, in **Sifayne's** fork (MIT). The fork's function grouping was clearly better than our earlier recompiler setup. On the same executable-only input:

| Metric | earlier setup | Sifayne fork |
|---|---:|---:|
| Function bodies | 18,360 | 9,672 |
| Covered MIPS instructions | 481,517 | 481,517 |
| Bodies with no detected return | 8,504 | 2 |
| Bodies with ownership gaps | 197 | 0 |
| Dispatch entry addresses | 40,848 | 40,848 |

The game executable needed no decryption. Two fixes were needed before the game ran correctly on a desktop host:

- **Code extent.** The default analysis span included data, which produced fake VFPU traps and labels that pointed into `.data`. Restricting the span to the real executable sections fixed both.
- **Delay slots.** JAL/JALR link and target capture across delay slots, including a non-standard `JALR rd`, had to be repaired.

Everything else in the first months was built on the classic recompiler model:

- recompiled guest code with a register file in memory;
- HLE of PSP firmware calls by NID;
- a GE (PSP GPU) command interpreter whose output is translated to the host GPU.

### 1.3 Timeline in one table

The reference scene throughout is **the opening road scene beside the truck**. It has heavy fog, ~2000 fog particles, an outdoor flashlight variant and a skinned character. "Standing at the truck" became the benchmark early on and stayed the most-measured stretch of the game.

| Date (2026) | Milestone | Truck frame |
|---|---|---|
| 6 Oct | Recompiled game reaches the main menu and its first in-engine cinematic on a Windows host | — |
| 7 Oct | First Vita GXM "capture host": replays recorded GE frames on GXM, without game code | replay only: 640 ms at 1x |
| 8–9 Oct | First full ARM build on the Vita: game code, GXM at 2x, sound, movies, debug menu | **~1270 ms (0.79 FPS)** |
| 9–10 Oct | Draw merging, early culling, first native kernels | ~1000 ms → below 400 ms |
| 12 Oct | Asynchronous presentation, more native kernels | 172 ms |
| 15–17 Oct | Render-target coherence fixes, native flashlight, first architecture decisions | 79–88 ms (flashlight on), ~63–70 ms (off) |
| 24–25 Oct | Native sound engine; GU calls captured at API level ("ngu") and executed on GXM ("ngx") | — |
| 29–31 Oct | Pipelined present, shader variants, texture cache fix, native fog pass | 66.7 → 42.5 → 33.8 ms (off) |
| 1–3 Nov | Physics engine moved to C, memory and boot clean-up | ~28–31 ms (flashlight off/on) |
| 5–6 Nov | Street audit, fog mask at 128x80 before the main scene | **~25 ms (39.9 FPS)** |
| 9–12 Nov | New rule: no guest code in the final game. Test stand, recorders, native renderer F1. First announcement video (12 Nov) | — |
| 13–15 Nov | F1 replaced by a Vita RenderWare driver (VRW): menus, movies, HUD, world, then characters drawn natively | first driver builds slower than before: ~34 FPS (flashlight on) |
| 17 Nov | Full tour on the driver; PS2-version Travis model in the driver | median 17.1 ms over the tour |
| 20–21 Nov | All GPU-read geometry moved to CDRAM | **60 FPS with the flashlight on** |
| 22 Nov | Fight bench at an average of 60 FPS; fights closed | 60 FPS |
| 23–24 Nov | Polish and bug-fix stage: loads, movies on the hardware decoder, system fonts, save thumbnails | — |
| 25 Nov | "Beta 1": a PC builder that makes the Vita package from the player's own disc image (final archive: fix3, build vrw283) | "almost always 60, with dips" |
| 30 Nov | Test builds with a free camera and PS2 movies; decision to publish the sources under MIT with a prebuilt VPK | — |
| 1 Dec | "Beta 2": a one-click builder with a window; a build from a fresh download of the repository passes a clean install | — |
| 3 Dec | 0.2.1: the game starts on consoles that refused the shader compiler to it; a larger texture pool ends a crash between two town locations | — |
| 15 Dec | 0.3.0: the game's clock follows the display, so 60 FPS also looks like 60 (section 7.11) | 60 FPS, even motion |

### 1.4 State at the time of writing (30 Nov)

- **Truck scene:** 60 FPS with the flashlight on since the geometry moved to CDRAM (section 4.20).
- **Fights:** the fight bench averages 16.65–16.67 ms (60 FPS) in every phase; normal fights hold 60 FPS, with dips to ~58 only with one late-game weapon.
- **Full automated tour on the driver** (23 Nov, 222/222 points measured): median frame 16.68 ms, 216 points at 55+ FPS, 209 at 59+ FPS; worst point 21.2 ms. The first driver tour (17 Nov) had a median of 17.1 ms and 207 points at 55+.
- **Beta 1** (build vrw283, "fix3" archive) passed a clean install from scratch and an hour of story play with 0 errors in the log and no crash dumps.
- **Known slow places:** the burning shrine in one house (~46 FPS, at the Vita's blending limit), one boss spell effect (dips below 30 FPS), mirrors (55–57 FPS after one cutscene). See section 7.8.

The rest of this subsection is the earlier snapshot from 6 November, before the driver:

- **Full automated tour** (221 fixed camera points across the game, one launch, 67 min, no crash):
  - median frame 18.5 ms;
  - 221/221 points at 30+ FPS;
  - 102 points at 55+ FPS;
  - worst point ~33 ms.
- **Opening road scene:**
  - ~40 FPS standing at the truck;
  - Intro Road tour points at ~40 FPS.
- **Town with enemies:** average ~48 FPS; fight seconds ~40 FPS; calm seconds ~55 FPS.
- **Simple bright areas:** already at the game's own 60 FPS cap.
  - Note: the cap is 60, not 30. We wrongly assumed 30 for a while.
- **Flashlight interiors:** a dark theatre stage runs at 16.7 ms with the flashlight off and ~24.7 ms with it on.
- **Heaviest frame in the game:** the final boss fight, with up to 140 RenderWare atomics per frame.
- **Boot:** 35.4 s → 19.7 s after shader warm-up and self-test work.

The game was playable from start to end already then. At that point most of the frame was still the PSP's frame structure, replayed through layers of emulation. The work since then removed the graphics layers (section 7); the game logic is the remaining recompiled part.

---

## 2. Architecture of the hybrid port

### 2.1 Recompiled guest code

- **Size.** Every MIPS instruction becomes C. Each guest function is a `psp_func_X` wrapper around a body.
  - Guest code is ~12.8 MB of the ~14.1 MB ARM `.text`. That is about **27 bytes of ARM per MIPS instruction**.
  - The original PSP code is ~1.9 MB.
- **Register file in memory.** Guest registers live in one global structure: 32 GPRs, 32 FPRs, `fcr31` and 128 VFPU registers. Every "register" access is a load or store.
  - Because there is one global CPU state, **guest code can never run on two cores at once**. This fact shapes the whole threading story.
- **FPU.** COP1 instructions go through helpers that compute in double, classify the result, update `fcr31` and check for traps. VFPU instructions go through an in-memory register file.
- **Compiler setup.** ARMv7-A, Thumb, hard-float, NEON, tuned for Cortex-A9, at `-O2`.
  - An `-Os` experiment shrank guest code from 11.98 to 8.78 MB (−27%), but the main guest thread got 2–3 ms *slower*.
  - Instruction-count reduction ("R1") and inlined memory access were also net negatives on device.
  - Codegen-wide transforms are a closed avenue for us.

### 2.2 The guest memory model and its tax

PSP RAM is emulated in a host block, and the game ELF's own image (data, BSS, engine pools) is mapped separately. Every guest load checks the address window. Every guest store does more:

1. range checks for the module region and the RAM region;
2. the store itself;
3. a 64-bit increment of a global write serial;
4. a stamp into a generation table.

The table has one entry per 256-byte granule: 768 KB for 24 MB of RAM, far too big for L1/L2.

The generation stamps exist for coherence. The render side caches vertices and textures keyed by guest address plus generation. It must know whether the game rewrote a buffer since the last frame.

Measured cost:

- **Per access:** 90 ns per store (~57 ns of it serial and stamp) and 21 ns per load.
- **Per frame:** at the truck that was ~64k stores and ~144k loads, about **4–9 ms of pure tax**.
- **In code size:** the compiled batches contain ~71k read-helper call sites and ~50k write-helper call sites.

A boot-time memory benchmark tested whether memory type mattered. It measured dependent random loads over 8–24 MB in four kinds of memory: the newlib heap, a USER_RW block, a 1 MB-aligned USER_RW block and a 24 MB PHYCONT block. All four gave the same ~267–271 ns. The cost is the DRAM miss itself (~120 CPU cycles); the page type and TLB make no difference. So "move guest RAM to faster memory" is not a lever on the Vita.

### 2.3 HLE

- **Dispatch.** Firmware calls are dispatched by NID to C handlers. These cover I/O, display, GE, audio (SAS/ATRAC), threads, power and savedata.
- **Threads.** Guest threads are host threads, but they run one at a time under a **guest token**, as on the PSP's single CPU.
  - Later work added guest preemption points and moved the SAS mixer off the token.
- **I/O.** Disc reads come from the user's ISO through a virtual disc layer.
  - A path memo plus a pool of open image handles cut file opens from 7.8 to 1.5 ms per call.
  - Read-ahead was added for in-combat loads.
- **Audio.** The game's own sound engine was later rewritten natively ("sound309"). Its share of main-thread samples fell from 13% to 0.2%.
  - The frame time did not move. The renderer thread was the limit at that time. Section 4 covers this pattern.
- **Movies.** Movies are converted ahead of time. Full-screen movies play through `sceAvPlayer`; others are decoded as JPEG frames. The menu background movie is decoded by hardware straight into the game's decoder output buffer, and YUV→RGB runs on NEON (the scalar version cost 20–21 ms per frame).
- **Vblank pacing.** The HLE `WaitVblank` waits for the next 16.667 ms boundary of the process clock. This quantises frames to 16.7/33.3/50/66.7 ms. Section 3.10 shows why that matters a great deal.

### 2.4 GE → GXM: four generations

**Generation 1 (Oct): GE interpreter + PRIM front + render worker.**

- *Game and GE side:*
  - The game builds GE display lists in guest RAM.
  - The guest walks them in the HLE `UpdateStallAddr`, on the main thread.
  - A "front" snapshots the entire GE state for every PRIM and copies its index/vertex/texture spans.
- *Render worker (CPU1):*
  - It runs a private copy of the GE emulator on each record (decode, vertex conversion) and then submits to GXM.
  - At p278 (21 Oct), flashlight on, the worker spent ~54 ms per frame on ~293 PRIMs and ~72k vertices: **~140 µs per draw**.
- *Render-target coherence:*
  - The PSP reuses VRAM addresses with different formats and strides.
  - One address can be both a 32-bit colour buffer and a 1024-wide 16-bit buffer.
  - The game also uses framebuffer alpha as stencil and reads back the previous frame.
  - Each of these needed explicit handling: shared storage for sub-row aliases, stencil-in-alpha bridges, asynchronous VRAM→RAM transfers.

**Generation 2 (late Oct → now): "ngu" + "ngx".**

- *ngu* intercepts ~60 libgu functions at the API level instead of parsing GE words. Each `sceGuDrawArray` becomes a record with GE state blocks: transform with up to 8 bones, view, light, texture, raster.
- *ngx* executes those records on GXM on CPU1, with fragment and vertex program variants keyed by state.
- *Limits of this design:*
  - The data stays in PSP formats in guest memory: PSP vertex types, CLUT textures decoded by the CPU, PSP VRAM addresses used as buffer names.
  - The shaders reproduce the GE fixed pipeline: lighting model, texture functions, 8 alpha-test modes, colour doubling, depth 0..65535.
  - The game still builds ~900–1500 GE words per frame for context, clears, copies and markers. The HLE GE still walks them for callbacks and the clock.
  - The bridge alone (vertex/texture generation checks, material words) cost **~13% of game-thread samples, ~4 ms per frame**.

**Generation 3 (designed, then replaced): F1, a native scene renderer.** Section 6 covers it. It was to read the game's RenderWare objects once per frame, keep models and textures in GPU memory from load time, and submit GXM packets, with no GE state, no libgu and no PSP addresses.

**Generation 4 (since 13 Nov): VRW, a Vita RenderWare driver.** Instead of rebuilding the scene beside the game, we replaced RenderWare's platform driver itself, the way RenderWare games were moved between consoles. Section 7 covers it.

### 2.5 Threads and cores

- **Cores.** Vita applications get **CPU0–CPU2 only**; core 3 belongs to the system.
  - At one point we planned a sound thread on CPU3 because an idle counter showed it 20% busy. Don't.
- **CPU0 and CPU2:** the guest ("runtime") threads, with affinity CPU0|CPU2. The main game thread uses ~93% of a core.
- **CPU1:** the render worker, alone.
- **Worker pool:** lanes on CPU1/CPU2 for parallel kernels (particle field, skin packing).
- **Service threads:** log writer, movie, deferred work and a watchdog.

These assignments were learned the hard way (section 4.6). Our clocks are 444/222/222/166 MHz (CPU, bus, GPU, crossbar).

### 2.6 2x resolution

The scene is rasterised at 960x544, not upscaled at the end.

- Main colour and depth/stencil targets are scaled.
- Small utility buffers (shadow map 256x256, fog mask, effect buffers) keep their PSP size and semantics.
- Guest-visible addresses, strides and CPU readbacks stay in guest units. When the CPU needs pixels, they are converted back.
- Textures and FMVs are the originals.

---

## 3. Performance work, in order

### 3.1 Profiling tools (and which ones lied)

Most of the wasted time in this project came from trusting the wrong measurement. These are the tools we ended up with, roughly from least to most trustworthy.

| Tool | What it is | Trap |
|---|---|---|
| **Sampler** (`prof.log`) | ~640 Hz–1 kHz sampler: last guest function entered, plus an HLE column | Charges to the *last writer of the current-function tag*. Native code that does not set the tag bills its time to the previous guest function. It also counts waits and I/O as "hot". |
| **Sampled function timer** ("FN82") | Times 1 call in 8 and scales by 8 | Multiplies timer/HLE overhead by 8 as well. Small functions called 100+ times per frame look several µs more expensive per call than they are. One function showed 1.4 ms; porting it removed 0.3–1 ms. |
| **Subtree timers** | Exclusive buckets per game subtree; the sum equals the frame | ~1 µs per phase switch, about 13 ms per frame at 13k switches. Tag bytes can collide with bucket bytes. Unreliable across guest threads. |
| **GPU timeline "busy"** | Fragment busy per pass | Busy means "GPU occupied", including waits, not "pixels shaded". Prove pixel cost with a 1x diagnostic or a GPU-only change. |
| **Serial GPU bench** (GPUBENCH) | Each scene run alone with Finish in between | Adds ~0.45–0.6 ms of fixed round trip per scene. Small scenes look expensive. |
| **Frame-stage rows** | Per-iteration stage times | One version was cleared by another thread, so a row held 0, 1 or 2 game ticks. We read "two ticks" as "one slow tick". |
| **Inclusive call tree** | Device sampler samples propagated up PC edges taken from a desktop lockstep run, scaled to guest ms | The first view where guest cost stopped looking flat. Used to pick subsystems by inclusive ms. |
| **Slow-frame sampler** | Sampler split by frame duration (≥60 ms vs <35 ms), later with a guest call stack | Found event spikes that averages hid: animation clip decompression (5–39 ms per animation start), in-combat disc loads (180–360 ms), first texture decode (up to 150 ms). |
| **A/B phases in one run** | The build toggles a mechanism every N frames (e.g. 300) and logs per phase | **The only thing we finally trusted.** It removes run-to-run variance (~5% between launches), route differences and thermal drift. |

Two meta-rules came out of this:

- **Compare against the best accepted number for that scene, always with the same script.** Never compare against the previous build. We once "found" a +9.7 ms regression that was a script mixing non-truck windows into the "standing" metric.
- **Turn off diagnostics before you measure minimum FPS.** A once-per-second report on the display thread cost 10–15 ms on the frame it ran. It touched up to 53–65% of the "slow" frames in some classes. Moving it to its own thread took town frames over 33 ms from 1.5% to 0.3%.

### 3.2 First Vita frames: from 0.8 FPS (Oct 8–12)

- **Capture-host phase (Oct 7).** Recorded GE frames were replayed on GXM without game code.
  - The first run died on `sceGxmTextureSetMinFilter`, which is unsupported for `LINEAR_STRIDED` textures (`0x805B0009`).
  - A later run hit a data abort inside SceGxm. The cause was the order in which we freed scene bindings.
  - The first full truck replay at 1x took 640 ms, almost all of it waiting in `sceGxmFinish`.
  - Static material shaders, no texture sampling on untextured meshes and exact tile clipping gave 1.5–1.8x.
- **Full game on the Vita.** The first build ran the truck scene at 0.786 FPS. Then:
  - Mixed CPU/GPU vertex paths had fragmented submission into ~1003 draws per frame. Merging them per PRIM gave 184 draws and **0.786 → 0.858 FPS**.
  - Exact early culling before lighting/UV fallback, plus a per-PRIM matrix and position cache: **0.858 → 1.005 FPS**.
- **The big early jumps** each removed a whole category of work, between −80 and −210 ms per frame:
  - exact early culling;
  - reuse of resource preparation across frames;
  - an early bypass of the game's software clipping;
  - asynchronous presentation.

  In the same period, a CPU readback path for a bloom effect was found costing ~285 ms per frame. Long series of 1–5 ms tweaks in the same period wasted weeks. At ~100 ms per frame, though, the arithmetic changes: 2 ms is 2% of the frame, and such items become worth doing.
- **12 Oct.** The truck reached 172 ms. Guest code was 59 ms; the GE list path was 90 ms inclusive, 87 ms of it in PRIM handling.

### 3.3 Coherence and the render-target zoo (Oct 13–17)

The PSP game uses one region of VRAM as several things:

- a light-accumulation buffer that is the right half of another buffer;
- framebuffer alpha used as stencil;
- one address used with two pixel formats.

Our translation had made each use a separate GXM target with exports/imports through RAM. Fixes, each measured in the flashlight room:

- **Shared storage (D3).** A target inside another target's row (same format, same stride, offset smaller than the stride) became a view over the parent's storage instead of a copy. Room frame **170.7 → 147.3 ms**. The rejected alternative, GPU "column alias" passes, cost +56.7 ms.
- **Stencil semantics (D4).** Stencil stays in framebuffer alpha, but the bridge pass runs only on a real dependency, not per scene. This made the flashlight visible. Its cost was then optimised.
- **Format-conversion passes at guest resolution with 2x replication.** The conversion output is constant per 2x2 block, so the GPU did 1/4 of the arithmetic. Room **179.0 → 144.2 ms**.
- **Native flashlight.**
  - The PSP technique uses 5–6 geometry passes: a light-view depth map, receivers re-drawn with depth EQUAL and a projected cookie, a stencil volume, smoothing, an aux scene and a multiply.
  - We replaced it with our own shadow map and an in-shader beam.
  - Dropping a per-frame serial drain for a shadow transfer saved 40 ms per frame. A GPU clear replaced a CPU memset (24 ms per frame). The exposure probe was served from history, saving a 45 ms readback wait per miss.
  - Result: room 66–84 ms, against ~117 ms for the replayed PSP path.
- **GPU memory budget.** A build died at 227 MB in 77 GPU blocks.
  - Every 2x target kept private depth+stencil.
  - Addresses used with two formats lived as two targets.
  - The fix is a budget per class, private depth only where needed, and one storage per PSP address.

### 3.4 The first honest frame budget (Oct 17–21)

An inclusive profile of the truck with the flashlight on (p262–p266) gave this picture:

| Resource | ms/frame | What fills it |
|---|---|---|
| CPU0 | 79 | 60 guest + 13 HLE (GE walk and capture) + ~4.5 scheduler/handoff |
| CPU1 render worker | 54 | 42 ms in the PRIM stage for 293 PRIMs (~140 µs each) |
| GPU | ~73 busy | ~60 ms of it pixel work at 2x (1x A/B) |

- **Guest instructions:** 0.66 M MIPS instructions per frame, down from 2.65 M before natives. On a real PSP that is roughly 2–8 ms of CPU time. The PSP CPU was never the limit in this scene. The *emulation layers* were.
- **The conclusion we wrote down then:** every layer was correct, and together they cost 2–3x the budget on all three processors at once. That means instruction-exact guest code, natives transcribed literally with exact FPU and per-store write tracking, a GE stream walked on CPU0 and re-decoded per draw on CPU1, and PSP multipass effects at 4x the pixels. Tweaks inside one layer could not reach 33 ms.
- **A 21 Oct audit** of 455 device logs (2.4 GB) found a **lost build flag**. Guest preemption and moving the SAS mixer off the guest token were env-var opt-ins. They silently dropped out of the build between two labels and stayed off for four builds. SAS cost on the token went from 0.68 to 6.9 ms per frame. Restoring the flags, a native final-copy kernel and index batching gave **73.5 ms (flashlight on) / ~61 ms (off)**.

### 3.5 Native sound, ngu/ngx and shader variants (Oct 23–29)

- **Native sound engine (c307–c309).** CPU0 freed, frame unchanged. CPU1 (GE parse, 34–41 ms per frame) was the limit.
- **ngu/ngx.** First run in "shadow mode" beside the old path, then switched over. Lessons from the switch-over:
  - **One fragment program per state variant, not one uniform-driven shader with `discard` everywhere.** The GPU went from 300 to 136 ms per frame. A shader that can discard turns off PowerVR hidden-surface removal for every draw that uses it.
  - **Display copy on the GPU** instead of through a CPU overlay: 129 → 4.7 ms.
  - **Never GPU-write memory not mapped with `sceGxmMapMemory`.** A transfer copy into a calloc'd overlay crashed the GPU.
  - **Never retire or recreate a render target inside packet submission.** The completion path re-enters it, and the result was a stack overflow. The Sony core dump showed it immediately; our log-based guess had been wrong.
- **Vertex streams cached across frames instead of copied per frame (P3).** The truck locked at 66.7 ms, then 50.1 ms with fog-mask sprite skipping and vertex variants (P6).
- **Pipelined presentation through display slots (P7).** Truck **42.5 ms** (flashlight off). The GPU was now the limit at ~40 ms.
- **Specialised fragment variants (P9).** 6–26 instructions instead of 40–290, with direct texture reads. GPU fragment time 32.7 → 26.6 ms. The frame did not change; the guest was the limit by then.
- **Variant compile failures (P10).** In every building, the flashlight's beam+shadow variants had **silently failed to compile** on the device's runtime shader compiler. The trigger was a `float2 tp[4] = {...}` array plus a loop of `tex2D`. Every lit draw fell back to the slow generic program. Fixing it took the mirror room from **182 to 53 ms**.
  - Skinned vertex variants compiled but failed `sceGxmShaderPatcherRegisterProgram` mid-game, while registering fine at boot. Now every listed variant is compiled at boot from a cache file: 61 variants in 0.17 s on the second boot.

### 3.6 The texture cache bug (P41, Oct 30)

`ngu` re-decoded textures because it believed they had changed when they had not:

- the 256-byte generation granules were too coarse;
- mostly, for 4-bit textures, the invalidation range covered (start|mask)+1 palette entries (1 KB), while their 16-entry palettes sit 64 bytes apart.

Comparing source bytes and covering only the reachable palette entries fixed it. One cutscene went **52.6 → 30.7 ms**; gameplay median went to ~17–21 ms. After this, a whole tour run had 49 texture decodes against 595k cache hits.

### 3.7 Fog (Oct 29 – Nov 6)

The game's fog is a full-scene re-render into a mask buffer plus ~1000–1800 additive cloud sprites, composited over the frame. Our native version went through several looks:

- **fog1–fog5:** an own mask pass from the main depth buffer, 3D layered noise, density fitted to the truck field. The look was accepted.
- **fog7:** fixed "swimming" on camera orbit. Slices now cross the world X/Z axis each ray runs along, instead of the view axis.

The cost work:

- **P78 auto A/B at the truck (flashlight off):** as-is 40.7 ms; no fog pass 33.5 ms; no pixels at all 33.4 ms. 33.4 is the game's own vblank cap, so the fog pass *was* the limit.
- **Mask at 128x80 instead of 256x160:** 33.8 ms. The truck reached the 30 FPS cap with the flashlight off.
- **Later (stfix6):** the mask drawn *before* the main scene, from the previous frame's depth, at 128x80. Truck **34.2 → 39.9 FPS**, look unchanged on the device. 4.4 ms still separates it from "no fog". Fragment count does not scale it. We suspect per-primitive tile cost from ~1000 overlapping quads, but this is unproven.

Fog dead ends (all measured):

- half-resolution compare variants: a quarter of the pixels wrong *and* slower;
- a "one-pass composite": slower, and off by 1/255 in ~25% of pixels;
- splitting the mask every second frame: worse p95.

### 3.8 Physics, animation and spikes (Nov 1–2)

- **Physics.** The whole physics engine was moved to C in one go: six parallel agents plus shadow verification. Truck 32.5 → ~29 ms; a cliff scene with 674 records 43 → ~40 ms. Part of the truck gain was later traced to a bug that drew less (section 4.4). Section 4.1 explains why this port still has to be redone.
- **Event spikes.** A guest call-stack build plus the per-slow-frame sampler found:
  - animation clip decompression: 5–39 ms per animation start, with software `sqrtf` inside;
  - disc loads during combat: 180–360 ms on a weapon swap;
  - first texture decode: up to 150 ms.

  Porting the decompressor, `sqrtf` and the libc string functions natively removed the first. *Check libc/libm emulation early: it is cheap to replace and sits on every hot path.*
- **Desktop lockstep batches** needed `#pragma clang fp contract(off)` to stop the compiler from fusing multiply-adds and changing results.

### 3.9 Pool wakes, conservation of milliseconds (Oct 31)

A/B of the skin-packing pool:

- the packing itself went 2.14 → 1.08 ms;
- the frame stayed at 42.7 ms;
- the freed time re-appeared in another native kernel.

The pool's wake latency was **~1.6 ms per call** (max 3.9 ms), with joins of ~1.75 ms. The main guest thread was 92% busy in every phase: it spun while waiting instead of idling. We saw the same "conservation" in three separate experiments: removing main-thread work never moved the frame. The critical path was lane scheduling, not guest compute.

### 3.10 Vblank quantisation

`WaitVblank` snapped to 16.667 ms boundaries. At the truck the guest ran 31.1 ms against a 33.3 ms boundary: a margin of 2 ms. So **+2 ms of work = +17 ms of frame**. This explains three earlier observations at once:

- why 0.5–1 ms wins were invisible;
- why the flashlight (+3.5 ms guest) gave a 37 ms *average*;
- why freed milliseconds "moved elsewhere".

Two consequences:

- The target is not "another −1 ms". It is "guest ≤ 27–28 ms and GPU ≤ 30 ms in every scene, with margin under the boundary".
- Do not "fix" pacing by flipping buffers from the game thread. We tried it, and present blocked the game thread for ~30 ms every few frames: 22 FPS instead of 31 at the truck. A queued, non-blocking flip on the display thread is the right shape.

### 3.11 Street audit, pass chain and per-record cost (Nov 5–7)

- **Half the recorded draws were discarded.** Per frame, 430 draws were recorded and 235 executed. The game re-draws the world and the cloud sprites into the PSP fog mask, and our renderer throws that away to draw its own fog. Estimated waste: 3–4.5 ms per frame of CPU on recording alone.
- **The truck GPU frame was mostly the PSP pass chain, not the world.** Serial bench:
  - world 150–170 draws, 8–9 ms;
  - everything else 9–15 ms over 8–11 scenes: display conversion, foot shadow, shadow blur, mask stretch, composite (two full-screen passes at 2x), grain, HUD.

  In short: the Vita GPU is many times faster than the PSP's, and we were using it wrong. We folded steps behind switches: show the main buffer directly instead of copying, a colour-only one-pass composite, a composite that reads the 128x80 mask directly, the foot shadow drawn into its own surface. Scene cropping later cut tiles by 75% (51.4M → 13.1M) and the GPU did not change. **The "cost" of small scenes in serial benches was mostly the bench's own round trip.**
- **Render-thread cost per record** was the limit in crowded scenes: (draw − texture) / records = 45–49 µs per record in every scene.
  - A validated texture-slot memo and cheaper record encoding brought it to **35 µs**.
  - Texture binding time no longer degraded after visiting other levels (3.4 → 1.0 ms at the truck).
  - Town average 44 → 48 FPS; worst second 29 → 35 FPS.
  - With mobs, the GPU idles: records per frame go 163 → 306 in fights because effects *clone models*. The render thread then sets the frame.
- **Native effect tick and physics store path (store1).** No fight gain: 39.9 vs 40.4 FPS. 86% of effect slots still took the generated path. This led to the "no penny changes" rule (section 4.17).

### 3.12 Flashlight GPU cost (Nov 3–11)

- **Indoors, the beam is per-pixel work inside the cone.** Culling draws outside the cone gained nothing: 82% of beam draws were outside the cone, but the shader's `cone > 0` branch already made those pixels cheap.
- **On one dark stage:**
  - main scene 16.8 ms GPU without the beam, 25.0 ms with it;
  - shader 70 instructions with beam+shadow vs 9 without;
  - 361k of 924k fragments inside the cone;
  - the shadow map pass 1.6–2.1 ms.
- **A faster beam formula ("LC2")** gave −2 ms of frame. It was rejected on sight because the light no longer reached the floor. The offline check had used random inputs instead of the *recorded draws*, and the device compiler handled the changed sampling differently. Section 4.13 has the lesson.
- **Where the remaining cost has to go.** The remaining 8.2 ms is structural. Almost every draw in this game is alpha-tested and blended, which kills hidden-surface removal. Every hidden fragment then pays the 70-instruction shader. The fix belongs in the native renderer: mark materials that are truly opaque at load time (section 6).

### 3.13 Memory (Nov 3)

- **The dead old renderer.** Its counters were zero for a 160,950-frame run, but it still held **~34 MB of CDRAM and ~46 MB of user RAM**. Allocating on first use returned 43 MB of user RAM and 32 MB of CDRAM.
- **Render targets allocated at 272x2 rows always.** 1024x64 16-bit strips took 4.25 MB instead of ~1 MB. One target creation failed with OUT_OF_MEMORY and leaked its 4.25 MB.
- **The newlib heap.** It is a fixed 128 MB block, so heap growth does not show in the free-user figure. `size_user` is a signed `int` printed with `%u`, so "4 GB free" really meant "−1 MiB".
- **Debug diagnostics in the texture path.** One did a linear scan of every texture/target pair seen since boot. Bind time grew from 12 to 100+ µs over a long run. A hash table fixed it.
- **Recorder memory.** The data recorder (section 5) first allocated its tables per file from the game heap. Movies then died on the next decode for lack of contiguous memory. Recorder memory now comes from a separate `sceKernelAllocMemBlock` outside the heap (~25 MB).

---

## 4. Mistakes and dead ends

This section is the most useful part of the document. Each entry gives what we believed, what we did, what happened, why, and the lesson.

### 4.1 "Bit-exact" native ports are emulation in disguise

- **Belief:** a native C version of a guest function is safe if it reproduces the MIPS function bit for bit, and a lockstep route with tens of thousands of checkpoints proves it.
- **What we did:** many "natives" kept guest registers, `fcr31` flag emulation, dead stack writes, per-op FPU helpers and checked per-word guest accessors. One batch of 12 exact leaves gave ~0.6 ms total out of 40 ms of guest time. The physics engine port (255 functions) followed the same rule: every float operation went through the double-precision `fcr31`-updating helper.
- **What happened:** these ports kept every cost of emulation. A November audit sorted all ~500 entry points we had replaced:

  | Category | Entry points |
  |---|---:|
  | Real native code | 133 |
  | Hybrid | 44 |
  | MIPS in other words | 330 |

- **Why:** an instruction-faithful transcription is still one helper call per load, store and FPU op. It cannot be fast.
- **Lesson:**
  - Port as normal Vita C: host types, one pointer translation per object, ARM float/NEON, no register mirroring except the result the guest caller reads.
  - Verify by **behaviour**: the live data the game reads afterwards, with tolerance where float rounding differs.
  - Do not require trace equality.
  - Never call a function "native" without reading its body. Docstrings and commit messages lied.

### 4.2 "Native" code that still mirrors the guest is still the guest

- **Belief:** a C function that builds the same vertices for the guest's immediate-mode layer is a native effect.
- **What happened:** the death-smoke port wrote immediate-mode vertices for the guest pipeline and re-entered generated bodies. It was rejected: the game must run as a game designed for the Vita.
- **Lesson:** native means a Vita subsystem with its own data and update loop, drawn straight through GXM. The game hands it events and state ("smoke at this bone"), and the replaced guest subtree stops running.

### 4.3 Sampler misattribution

- **Belief:** the sampler's hot list showed where the time went.
- **What happened:** native code that did not set the current-function tag charged its time to whichever guest function ran last. Wrappers for skinned and static models and matrix-stack leaves hid their cost under unrelated functions. Wait loops and I/O dominated whole-run samples. Leaf ports were sized from "hot" functions and moved nothing.
- **Lesson:**
  - Tag every native entry.
  - Rank only gameplay windows.
  - Check the HLE column.
  - Prefer inclusive subtree milliseconds from a call tree, or A/B phases.

### 4.4 The 39 FPS that never existed

- **Belief:** one build reached 39 FPS at the truck, and later builds regressed.
- **What happened:** that build drew less. Its physics port broke an immediate-mode helper: the scene layout differed (main scene 122 draws vs 140, other scenes 28/26 vs 8/2) and GPU fragment busy was ~20% lower. Play sessions on the console had never shown 39 FPS.
- **Lesson:** before using a build as a baseline, check the per-scene draw counts. A "faster" build that renders less is a bug.

### 4.5 Building fixes without proving the cause

- **What happened:** four consecutive device builds tried to fix a flashlight stall in two rooms. Each fixed a real but secondary cost and changed nothing. The decisive facts came from two things:
  - a full desktop frame record (every draw, model draw and block transfer) plus buffer dumps on both platforms;
  - one falsification experiment.

  The real stall was a serialising drain: a GE command the capture front rejected joined the whole render worker, 100–150 ms per frame.
- **Lesson:**
  - Record one frame on the desktop host and compare it with device dumps.
  - Try to falsify the hypothesis offline.
  - State the expected effect in numbers *before* asking for a device run.
  - Say plainly when a build is only diagnostic.

### 4.6 Changing thread affinity "to free the game's core"

- **Belief:** moving the guest threads' mask from CPU0|CPU2 to CPU1|CPU2 would get idle helpers off the game's core.
- **What happened** (truck, flashlight off):

  | | Before | After |
  |---|---:|---:|
  | Render worker per frame | 10.4 ms | 33.5 ms |
  | Render worker preemptions | 0/s | 13/s |
  | Frame | 33.5 ms | 41.7 ms |
  | GPU busy | 88% | 65% |

  The guest spent up to 57% of its time waiting for a free output buffer.
- **Lesson:**
  - CPU1 belongs to the render worker alone.
  - A cached object built from a header-only change kept the old mask in one of the "revert" builds. Our build cache did not hash runtime headers for runtime objects. When you change a header, check the thread-bind lines in the log before you trust the result.

### 4.7 Skipping boot self-tests halved the FPS

- **Belief:** the renderer self-tests at boot are diagnostics, and skipping them saves ~7 s of boot.
- **What happened:** FPS dropped by more than 2x. The self-test results opened the fast render gates; without them those paths stayed off.
- **Lesson:** make self-tests cheaper or set each gate explicitly. Diff the gate lines of `boot.log` against the previous run before shipping any boot change.

### 4.8 The decompiler said `void`

- **What happened:** a vector-normalise helper was rewritten from Ghidra pseudocode, which declared it `void`. The original returns the length in `f0`. Distance checks then read a stale `f0`. On the device the player character vanished and the end credits started.
- **Lesson:** before replacing any guest function, list what the old port or the generated epilogue writes to `v0/v1/f0`, and keep those outputs. Decompiler signatures are guesses.

### 4.9 Native code that consumes half of a guest producer/consumer pair

- **What happened:** a native mesh path pushed whole meshes through a range table that the game fills in one pass and reads in another. When the two passes saw different object sets, every later entry shifted. It crashed far away, in a motel zone, inside the software clipper.
- **Lesson:** when you replace one side of a guest-paired structure, replace both sides together, or stay out of the shared structure entirely.

### 4.10 Shared guest tables and stale memory views

- **What happened:** an old inline memory helper did not know the game ELF image is mapped separately from RAM, so reads there returned zeros. The native pool allocator faulted at boot. That cost two device runs: the code was `__vita__`-only, so the desktop shadow could not catch it.
- **Lesson:** use exactly one address-translation path. Any device-only fast path needs a device-equivalent desktop check, or it should not exist.

### 4.11 "GPU-bound" claims without a GPU-only A/B

- **Belief:** a build was GPU-bound because the GPU timeline was 95% busy.
- **What happened:** "busy" included waits. One GPU change cut GPU busy by ~1.2 ms and the frame by 0.22 ms. Another run removed 4.6 ms of GPU work and the frame stayed at 42.7 ms. The truck had become guest-bound in the meantime.
- **Lesson:** frame = max(CPU path, GPU path). Call anything "GPU-bound" only after a GPU-only change moved the frame. A 1x diagnostic shows which passes scale with pixels. Label it as a diagnostic; it is not an option.

### 4.12 A separate pass for the flashlight beam

- **Belief:** a beam in its own pass, maybe at lower resolution, is cheaper.
- **What happened:** three separate attempts gained ≤5 ms. A separate pass re-does texture and alpha-test work, so it cost 2.3x the inline beam at equal resolution. Outdoors, replacing the PSP stencil-bounded cookie passes with a per-pixel beam was rejected twice: frames went 86 → 117 ms and 80 → 175 ms, and the beam lit only the fog. Two more builds A/B'd shader variants that the outdoor draws never reached. The "beam draws = 0" counter was already in the old logs.
- **Lesson:**
  - Before any experiment, grep the git history for the topic and confirm from existing logs that the targeted path runs in that scene (a counter > 0).
  - Bound per-pixel effects by the geometry that bounded them on the PSP.

### 4.13 Offline proof on synthetic inputs

- **What happened:** the faster beam formula matched the old one on 2M random inputs. On device the floor lost the light.
- **Lesson:**
  - Prove visual changes offline on the *real recorded draws*, draw by draw.
  - Remember that the device's runtime shader compiler is not the offline one.

### 4.14 Host tests on invented fixtures (NRW)

- **What happened:** a native render walk was built in five work packages with host tests. It never engaged on the device. The fixtures used an atomic render callback the game never installs; the real game uses another one on 76% of atomics. 1.2 M units fell back with "why = callback". In the second build, one false "mutation" detection turned lighting and skinning off, and 854 fallbacks had no reason logged.
- **Lesson:**
  - Host tests are necessary, never sufficient.
  - Test on data recorded from the device.
  - Make every fallback log its reason.
  - Make the device run produce its own A/B and engagement counters.

  This failure is why the test stand and the recorders exist (section 5).

### 4.15 Moving GE parsing to another core

- **Belief:** walking the GE list asynchronously on CPU2 would free CPU0.
- **What happened:** the frame got +4.4 ms (flashlight on) / +4.9 ms (off) slower. CPU0 still built a callback and timing plan per command. The frontier waited on the worker before dependent accesses. A single exclusive CPU2 "lease" made SAS and the pool fall back to synchronous paths.
- **Lesson:** adding threads gives no speed by itself. Remove the duplicated representation of work instead of moving it.

### 4.16 Speeding up the emulation layer

- **What happened:** we proposed faster guest loads and stores, registers held in C locals and cheaper stamps. It was rejected: the plan is to *remove* the MIPS layer, not to keep it. Measured codegen-wide attempts (`-Os`, instruction-count reduction, inline memory) were all negative anyway.
- **Lesson:** the answer to "MIPS is slow" is to rewrite whole subsystems natively.

### 4.17 Penny changes on the device

- **What happened:** two micro-builds removed less than 1 ms each, too little to be worth a device session. On top of that, vblank quantisation (3.10) makes sub-2 ms changes invisible.
- **Lesson:** merge small proven changes silently into the next real build. Offer a device run only when a build is expected to remove several ms on the critical path.

### 4.18 Visual verification at 1 FPS

- **What happened:** early on, frames took 400–1000 ms. "I didn't see artifacts" was not evidence.
- **Lesson:** every approximation (float UVs, float skinning, culling) logs a sampled maximum delta against the exact path on the device.

### 4.19 Process and tooling mistakes

- **Separate Vita app for test builds.** A second title ID never registered: VPK install failed with `0x80101104` and LiveArea refresh found 0 items, even with a cloned `param.sfo`. We dropped it and swapped the eboot of the main app in and out instead.
- **VitaShell FTP quirks.** `DELE` replies 226 and `LIST` on a missing path returns the root listing. Never delete recursively by listing.
- **Thread priority.** A new recorder thread priority (`0x10000120`) was refused on the device (`0x80028023`). The error path leaked the 25 MB block on every attempt. Take thread parameters from threads that already run on the device; a host test cannot check them.
- **The Vita3K emulator** crashed at the truck, hung in a self-test under load and showed movies black. Many agent hours went into it without one useful gameplay result. We stopped using it; checks are offline plus real-device runs.
- **Relaunching loses the log.** The console keeps only the last two `boot.log`s. A one-off slow session (~21 FPS instead of ~31) was lost that way. Fetch logs before relaunching.
- **A manual play session without the recorder on.** A long manual session fighting every monster type produced no data, because the recorder for those subsystems did not exist yet. Before any manual session, list what is recorded and what is not.

### 4.20 Geometry in main RAM: the GPU cost nobody questioned (Nov 20–21)

- **What happened:** since the VRW driver (section 7) was written, every block the GPU only reads lived in cached main RAM (`USER_RW`, LPDDR): the mesh pool with all models (monsters included), immediate-mode geometry, fog-puff quads, the own player model, command data. Only render targets and textures were in CDRAM. Weeks of fight work optimised shaders, skinning, draw counts and CPU code around it.
- **How it surfaced:** a parameter-buffer test (48 MB instead of 16 MB) took CDRAM space, and one 8 MB render target silently fell back to main RAM: truck 50 → 32 FPS. That proved how much the GPU pays for LPDDR. A boot-file switch (`vrw_geo_cdram.txt`) then moved every GPU-read block to CDRAM.
- **Result:** truck 50 → 60 FPS with the flashlight on; a typical fight 44–45 → 58–60 FPS between hits; monsters in view no longer cost frame rate in play. The mesh pool first did not fit, because the texture pool reserved 48 MB but never used more than 22 MB. Pools were then sized by measured peaks (textures 32 MB, meshes 12 MB). One step too far pushed the 512×512 flashlight-shadow target out of CDRAM, and monster shadows vanished until the mesh pool shrank again.
- **Why we missed it:**
  - placement was decided once and never re-checked;
  - the symptom pointed elsewhere: vertex-stage cost of ~150 ns per index that pixel clipping did not reduce, which we blamed on shaders and skinning;
  - the only free-CDRAM log line was taken at boot (~93 MB free), so "VRAM is plentiful" became the belief;
  - CDRAM allocation failures (`0x80024309`) fell back silently.
- **Lesson:** check the memory type of every GPU-read block before chasing GPU "vertex cost". Log every allocation with its memory type and a running CDRAM total. Make CDRAM failures loud. Size pools from measured peaks.
- **Follow-up.** The boot-file switch became the default in the code for Beta 1 (section 7.6). On 22 Nov, a full tour ran out of CDRAM again (a black screen instead of a cutscene): effect buffers were never freed. They are now freed on every location load, and a refused buffer falls back to main RAM instead of staying disabled. A 25 MB texture pool then proved too small for one town transition (peak 27 MB) and crashed the game there, so it went back to 32 MB.

### 4.21 Calling C "native" when it still reads the PSP's memory

- **What happened:** a 14 Nov audit of all 344 replaced guest functions in a driver build found that none met a strict definition of native. 48 still ran the guest body; 90 built or read GE/GU commands; 178 used guest calls, MIPS registers or a fallback to the guest body; 11 were C working on PSP memory only. Physics, camera, skinning, particles, fog, the flashlight and the sound engine were all "C over guest data". The word "native" had drifted to mean "written in C".
- **Lesson:** code that reads the emulated PSP memory, enters through MIPS registers, falls back to guest code or touches GE/GU is an *adapter*, not native code. Label it that way in commit messages and reports, and keep a script that checks new code for these patterns.

### 4.22 Arguing with the device measurement

- **What happened:** the first driver builds were measured by the tester at ~34 FPS (flashlight on) / ~37 (off) at the truck, against 51–52 / 60 for the last pre-driver build. Our own derived metric said otherwise, and for a while we argued that the regression was not real. It was: the same frame metric on both builds confirmed a ~1.5x slowdown.
- **Lesson:** the console's frame counter, read the same way on both builds, is the ground truth. When a metric disagrees with what the tester sees, the metric is the suspect.

### 4.23 Offline fakes of Vita APIs that are kinder than the hardware

- **What happened:** the move of story movies to the Vita's hardware H.264 decoder (`sceAvcdec`) cost three device builds. The offline fake decoder released a picture after 3 access units and accepted any output-array size. The real decoder holds 4–5 access units, refuses an output array larger than 1 (every decode fails), and refuses the end-of-stream NAL and `DecodeStop`; switching movies needs Delete+Create (46–69 ms) on a worker thread.
- **Lesson:** an offline fake must reproduce every refusal and latency that device logs show before it is used to approve a build.

### 4.24 Re-inventing something that already worked

- **What happened:** menu background movies through `sceAvPlayer` took seven device builds of guesses. Every re-encode with x264 failed on `Start`. The working recipe was already in an older branch and in a code comment: copy the PMF's own H.264 stream into MP4 without re-encoding, and use `autoStart=1` for video-only files.
- **Lesson:** when something "used to work", diff against the build where it worked and read its comments before writing anything new.

### 4.25 Testing the developer's copy instead of what players download

- **What happened:** the one-click builder was tested in the working copy of the sources, where it built. The first build from a fresh download of the public repository stopped at a SHA-256 check of two source files. Git's line-end conversion (`core.autocrlf`) had stored 798 of 1050 files with other line ends than the working copy. The compiler does not care, but two build steps check sources by hash. The bug had been in every commit since the first; nobody had built from a fresh download before.
- **Fix:** `.gitattributes` says `* -text`, so every file is stored byte for byte, and every file of the repository was compared with the copy the release is built from (0 differences).
- **Lesson:** test exactly the artefact players get (a fresh clone or the ZIP, the same tools, a clean console), not the folder you work in. Until that test has run, "it should work" is a guess.

---

## 5. The method that works

After the failures above, the working process converged on this loop.

### 5.1 Record what the game really does

- **The recorder (`.shrec`).** It runs on the device in special "bench" builds. Per sampled frame it writes:
  - the renderer's *input*: camera, every rendered atomic with its geometry identity, local-to-world matrix, pipeline, bones, materials and lights, visible world sectors, fog, the flashlight, and pass structure globals;
  - the old path's *output*: the recorded draw stream with state blocks and vertex/texture blobs.

  Assets are not recorded; they come from the game's archive. Only "runtime object → archive entry" links are stored.
- **The second recorder** (`.shsim`, for effects, physics and characters). It records every simulation substep:
  - effect starts and live particles;
  - every physics body with shape, mass, pose and velocity, plus contacts;
  - each character's inputs and outputs: pad, perception, damage, animation graph state.

  All recorder memory lives in one ~25 MB block outside the game heap. A writer thread on CPU2 does the I/O. A one-hour fight session is ~3 GB.
- **Version 2 of the format** adds the fields the native renderer stages found missing. Examples: the transparent list at its entry, per-atomic light candidates, sector ties, MatFX layer textures and UV matrices, morph weights, the PVS result per sector. Every field is justified by a reading of the guest code. The reader validates both versions.

### 5.2 Drive the game to every state: the test stand

A scripted executor reads a scenario file from the memory card and drives the game through one interface (`zone`, `give`, `equip`, `cheat`, `wave`, `look`, `record`, `igc`, `anim`, ...). The scenario code never calls guest functions directly; today the adapters are thin, and later they will point at native subsystems.

What it covers so far:

- **Camera fly-through.** All 222 catalogue points plus 5 zones the developer menu lacks. The developer menu had stale entry filters from an earlier level layout, which we found by cross-checking spawner filters against door triggers. The fly-through also played all **53** in-engine cutscenes. It starts them the way the game does: by sending the cutscene relay message, not by poking trigger objects.
  - First F1 data set: 262 files, 2401 frames, 476 MB.
  - With fights and bosses: ~4500 frames.
- **Monster spawner.** Every monster type and boss in its native zone. Types load only in zones that have their spawner.
- **The animation and state coverage stand.** For every character type it:
  - plays every animation clip in full;
  - enters every animation-graph state in a context the graph itself would enter it from, checked against the graph read from game memory;
  - runs grab/QTE pairs the way a player would: mash vs prompted button, won and lost;
  - performs finishing moves after a real knockdown by damage. Forcing the "fallen" state does not make an enemy finishable.

  Its bookkeeping:
  - A "have" file skips what is already recorded.
  - A method that gives no result once is switched off for the rest of the run.
  - A crashed item is blacklisted, and the run resumes after it.
  - A zone classifier excludes zones with walk-in exits, so the stand never wanders into a zone change.
  - Invulnerability and a no-grab flag are separate bits. Invulnerability alone does not stop grabs.
  - Teleports go through the game's own preset entry path. Plain zone loads across areas leave the map bookkeeping half-initialised.

  Coverage after a manual session was 66% of clips and 64% of states. After the stand runs finished it is 523/523 clips (100%) and 599/638 states (~94%). The remaining 39 states were proven unreachable in normal play.
- **Rules learned the hard way:**
  - Forcing a state outside its context crashes the game. A finisher with no target dereferences a null setup; a weapon event fires with bare hands.
  - A fatal error in a scenario now closes the game cleanly instead of hanging.
  - Recording with invulnerability during a lethal grab desynchronises the scene. Such records are not reference data for physics or synchronisation.

### 5.3 Rebuild offline, check against every recorded frame

The replacement subsystem is written as platform-neutral C. It is compiled for the PC and run in a replay harness against **all** recorded frames, comparing its output to the recorded output of the old path. Comparison is semantic, with stated tolerances (clip-space position in pixels, colour in 1/255 units, UV, fog), not bitwise. Every stage gets a PASS/FAIL/MISS report per item. Each MISS is attributed to an owner: a later stage, another subsystem, or a recorder gap.

### 5.4 Shadow mode, then A/B, on the device

- **Shadow mode first.** The device build runs the new path beside the old one and logs engagement counters (live vs fallback, by reason).
- **Engagement threshold.** Before installation, the PC stand predicts the live share from the same zones. The device must land within 2% of the prediction. If it does not, the run itself must show why.
- **Then A/B in one run.** The build alternates old/new every 300 frames on a scripted route. It logs per-window CPU/GPU numbers, and the recorder captures both paths at the same points.

### 5.5 Switch piece by piece, with a rollback branch

- The GE-translation renderer is frozen on its own branch as the rollback point.
- The native renderer lives on its own branch and merges only after device verification.
- Every build report states its base, the fixes it includes, what changed against the build on the console, and what is *not* in it.

### 5.6 Decisions only by numbers

- Pick work by inclusive milliseconds of a whole subtree, never by self time of a leaf.
- Every estimate is labelled as one. Our estimates were typically 2x optimistic.
- One mechanism per device build, judged by A/B phases against the best accepted number for the scene.
- On any crash, parse the Sony core dump (`psp2dmp`) before reading the game log. If SP is outside mapped memory and there are no stack contents, it is a stack overflow.

---

## 6. The native renderer (F1): design, and why it was replaced

*This section describes F1 as designed and validated offline up to 12 November. On 13 November F1 was dropped in favour of the VRW driver (section 7). The offline stand, the recordings and many of F1's findings carried over.*

### 6.1 What F1 is

F1 is a scene renderer written the way a Vita game would have one:

- models and textures live in GPU memory from load time;
- the frame is assembled in host structures;
- visibility, sorting and lighting run on ARM/NEON;
- the render thread (CPU1) receives ready GXM packets.

The core is platform-neutral, GXM is a thin backend, and resolution is a scale factor (2x on the Vita).

**The boundary.**

- *Input.* The game still owns its RenderWare objects (clump, atomic, frame, camera, light) in guest memory. F1 reads them once per frame through **one adapter file**, the only F1 file that knows guest layouts. When the character logic becomes native (F4), the adapter is replaced and the core is not.
- *Replacement.* F1 replaces whole guest functions: the main scene pass program, the transparent list build and sort, the fog-mask pass, the lamp pass, the sector group walk and the sector geometry callback.
- *Temporary write-back.* Until F4, F1 writes back the few values the guest reads from the renderer, such as the transparent list and sector ties. These are marked for deletion.
- *Output.* One double-buffered frame object: passes with logical targets (MAIN, LAMP_SHADOW, FOOT_SHADOW[n], FOG_MASK, GLARE, PHOTO, MIRROR, UI) and sorted packets (program key, state, GPU buffer references, uniform-ring offset). The backend knows neither GE nor RW. PSP VRAM addresses do not exist in F1.
- *Removed by F1.* The ngu bridge, the GE executor in the render thread, the direct sceGu passes, the flashlight's reconstruction of the lamp matrix from pairs of recorded draws, the fog-mask "swallowing", and the never-engaged native walk branches.

**What the recorded data told us about the game** (all ~4500 frames):

- Four atomic render callbacks exist: 76.4%, 15.4%, 6.4% and 1.8% of atomics. The one the earlier native walk was built around is never installed on an atomic.
- Pipelines: skinned on 78% of atomics, default, all-in-one, skinned MatFX.
- 26 input vertex types; textures are only CLUT4/CLUT8 (plus a handful of 16-bit ones) and ≤128 px.
- At most 7 lights and 9 passes per frame.

### 6.2 Stages and their status on 12 Nov

| Stage | Content | Status (12 Nov) |
|---|---|---|
| E0 | PC replay stand: `.shrec` reader in C, input/output pairing, per-stage report | Done. All recordings pair; the reference world matrix equals the atomic's local-to-world matrix minus an integer origin per view (max rel. dev. 9.3e-7). |
| E1 | Models and textures from the game archive in GPU form: vertex streams as stored, u16 indices, CLUT → P8 + palette (no RGBA decode), unswizzled at load | Done. The whole archive loads with 0 refusals. 159k mesh rows pass, 0 fail. Misses are effects with runtime-written vertices (F2) and 2D (E7). |
| E2 | Scene snapshot: views, instances, bone palettes, light sets, material state, frame tree | Done, 0 FAIL. Found: native GPU-skinned meshes had never been flagged, so the check covered 5k draws instead of 120k. Fixed. |
| E3 | Pass list and per-pass draw lists built natively: own frustum, group walks, transparent deferral and far-to-near sort | Done. Program order, membership, transparent order and state: 0 FAIL. |
| E4 | Materials, lighting, shader selection, 7 blend classes, **opaque marking at load** | Done. State 342k / 0 fail; clip position max 0.014 px; lit colour max 2/255; fog and variant 0 fail. |
| E5 | GXM mapping: program keys, generated Cg, uniform layout, blend info, reversed depth on the shared buffer, samplers | Done on PC. 0 FAIL over 4382 reference frames. 17 vertex keys, 13 fragment keys, 23 patched fragment programs; 18,949 of 353,322 draws refused, each with a reason. All 30 generated programs compile offline. A boot-only device build is ready but not yet run on the Vita: it compiles and registers the set at boot and draws nothing. |
| f1rec | Recorder format v2 + a 12-zone scripted tour (~11–14 min) | Built and run. Over the tour plus all old recordings, E0–E5 = 0 FAIL. It closed the open items: PVS-skipped sectors (F1 now evaluates PVS from the archive itself), blend-class comparisons, a recorder bug in the UV-animation rows, delta-morph streams (93/93). |
| E5b | Adapter on the device in shadow mode, engagement counters | Next |
| E6 | Flashlight: lamp from game data, shadow map from F1's own object list, beam in material programs | Planned |
| E7 | Special passes and 2D: foot shadows, glare probes, fog mask, mirror (stencil), inventory photos, gamma, text | Planned |
| E8 | Delete the ngu bridge, the GE path in the render thread, the 3D HLE sceGu and the dead native-walk code (estimate ~15–20k lines) | Planned |

The estimated size is ~10–12k lines in the build plus 2–2.5k for the stand. The estimate of the gain in fights ranges from −6 to −11.5 ms of CPU0 between two analyses. That is a hope, not a fact, until the device A/B.

### 6.3 Where the flashlight cost goes in F1

The beam's 8.2 ms GPU cost on the dark stage is solved by structure, not shader arithmetic:

1. Take the lamp from game data, not from reconstructed draw pairs. The boss arena then gets a correct beam too.
2. Draw only the objects whose bounding sphere intersects the lamp frustum into the shadow map, with a depth-only program.
3. **Get more fragments rejected before the expensive shader.** Almost every draw in the recording is alpha-tested and blended. At load, F1 checks texture alpha, material alpha and vertex alpha. If no texel falls below the alpha-test threshold and all alpha is 255, the test and the blend are no-ops, and the material is drawn as opaque. The image is identical by construction. Draw order is opaque, then discard, then blended.
4. Move the beam terms that are linear over a triangle to the vertex shader, but only after a per-draw check on the recorded floor draw.

Estimate: −3 to −5 ms GPU on the stage. Not measured yet.

### 6.4 After F1: no MIPS, no GE/GU, no HLE

The plan, in agreed order:

1. **Recording** (done).
2. **F2: effects.** A native effect pool replaces model cloning, which takes fight records from 163 to 306. One NEON pass. Estimate −2 to −5.5 ms in fights.
3. **F1: the renderer**, staged pass by pass with comparison.
4. **F3: physics, anew.** A world triangle tree built once, NEON, an own solver. The current C port is a literal transcription and is not used as reference. The old engine took 0.5–0.75 ms per body because of a brute-force pair search every step.
5. **F4: player and monster logic.** This is the biggest and riskiest part. The animation graph belongs here. Some character code (AI director, navmesh, world collision) is already semantic and stays.
6. **M: movies and the menu background** straight to GXM, without the PSP media path.

When F4 is done, the guest CPU, the GE command path, libgu and most of HLE have no callers left. The remaining recompiled code is then glue, and that is removed too. The end state is a Vita program that reads the original game data.

### 6.5 Why F1 was replaced

- **It kept PSP thinking.** The first native-render plan kept assets inside the emulated 32 MB PSP RAM and mapped that window for the GPU. It was rejected: textures belong in CDRAM in GXM format, and game objects should hold native resource handles instead of PSP texels and vertices.
- **The game patches its own GE lists at load time.** Research on the loaders showed that each mesh's resource block holds vertices, indices *and* a prebuilt GE list, and the loader writes texture addresses into those lists. Native textures therefore cannot go live without native geometry and native mesh drawing at the same time. A build that mixes old and new drawing for the same resources is not possible.
- **RenderWare already has the right boundary.** RenderWare games were ported between consoles by replacing the platform driver: camera begin/end, raster create/lock, texture read, render states, Im2D/Im3D and the geometry callbacks. The driver table sits in the game's executable. Replacing those entries puts the native code exactly where models, materials and textures are still meaningful.
- **Memory facts measured at that point:** ~74 MB free user RAM and ~82 MB free CDRAM in game. A boot self-test on the device found CPU-written, GPU-read buffers correct in cached main RAM (0 stale cells out of 38,400), and filling 1 MiB took 1.1 ms cached against 6.0 ms uncached.
- The F1 hybrid was removed in a build that became the pre-driver reference ("n0"): 51–52 FPS with the flashlight and 60 FPS without at the truck.

---

## 7. The VRW driver and the road to a release (Nov 13 – Dec 15)

### 7.1 What the driver is

VRW replaces the graphics-driver side of RenderWare: camera begin/end/clear, raster show/create/destroy/lock, native texture read, render states, Im2D/Im3D, and the atomic/world-sector render callback. Our build points those entries at our code.

| Layer | Responsibility |
|---|---|
| Game code and RenderWare | Gameplay, scene traversal, animation, rendering requests. Still recompiled original code. |
| Game adapter (`vrw_game`) | Reads the game's RenderWare objects (camera, raster, material, geometry, bone palette) and passes plain C values to the driver. The only layer that knows the game's object layouts. |
| Common core (`vrw/`) | Textures, meshes, render state, caching, and a frame description in the driver's own types (primitives, blend factors, depth/stencil ops). It is not a replay of GE command lists. |
| Vita backend (`vrw_gxm/`) | GPU memory, texture descriptors, shaders, passes, presentation through GXM. |

A build check enforces that the core has no MIPS execution context, no PSP HLE calls, no GE execution and no Vita API dependencies. Honest limits: the adapter still depends on the game's layouts; legacy GE submissions from unported code still arrive and are dropped by a sink; and a PC port would still need a PC backend, host builds of the runtime, audio, video and input. The core/backend split is a foundation for that, not a finished PC port.

### 7.2 Bring-up (13–15 Nov)

- **First builds.** The crashes of the first builds came from the old record bridge, which was no longer swept with the driver and leaked 60 MB in 26 s.
- **Order of coverage:** render states and Im2D (menus and HUD); movie frames (menus and movies became visibly smoother); the atomic/sector callback (world and static models); textures with transparent texels; by the evening of 13 Nov monsters, the nurse enemy and items. Skinning, lighting, fog, mirrors, the map's 2D tiles, inventory previews and screen effects followed over the next days.
- **The game's initial device state** (alpha test "greater than 0", vertex alpha on) turned blending plus `discard` on for all opaque geometry. Test and blend are now decided on the CPU when alpha is exactly 1.
- **Texture repeat.** All textures had been created linear-strided, which GXM clamps only, so ~95% of 3D draws emulated wrap with `frac()` in the shader: a dependent read. Power-of-two textures now use GXM linear layout with hardware REPEAT.
- **Post effects.** Rendering through an intermediate scene target and copying it to the display costs ~2.1 ms per extra pass, so frames go through it only when an effect needs it. The copy was checked on the device at 0 differing pixels.
- **The regression.** The first full driver builds ran the truck at ~34 FPS (flashlight on) / ~37 (off), against 51–52 / 60 for the last pre-driver build (section 4.22). Most of the rest of November went into getting that back and beyond.

### 7.3 Matching the original image

The reference for "what the original looks like" is the PSP firmware running on the Vita (Adrenaline), not a PC emulator: PPSSPP substitutes system parts such as fonts.

- **Flashlight.** The first driver flashlight was our own per-pixel spot model with a light map cut to 240x136. It looked smeared, worse than the game, and was slower. It was replaced by the game's own technique on GXM: two per-vertex point lights times a projected cookie, a light map at 2x the game's size (512x320), and a soft shadow compare. Monsters casting flashlight shadows was the acceptance condition. Rule: never port an effect coarser or heavier than the game's own.
- **Fog** had no depth test in the mask, so the truck and the player sank into the fog. Fog by depth fixed it.
- **Brightness.** Dark areas were 1.6–2.3x brighter than on the PSP. The cause was found offline: the PSP shows the frame from a 16-bit RGB565 display buffer with dithering. That drops the mean by ~2.5–3 levels and cuts near-black to 0, which eats most of the film grain's lift in shadows. A simulation matched the PSP reference shots within ~1 level in 6 zones. Our grain port itself was correct. Scaling the grain to what survives on the PSP's output brought shadows within ~1 level of the PSP.
- **Fonts.** Text spacing differed from the PSP because the system font came from PPSSPP's replacement font atlas. Font calls now go to the Vita's own `ScePgf` library, which opens the PSP fonts stored on the console.
- **Smaller fixes, each against the PSP:** a monster corpse drawn black (our driver forced blending on a MatFX glint pass that the game draws additively); white mirrors; a milky veil in a mirror room (light dust from a street fog field left in our copy); the player's weapon casting a flashlight shadow; save-dialog thumbnails (a 72-character host path did not fit the 64-byte `iconPath`, so the image is now copied into the save data through `sceAppUtilSaveDataDataSave`).
- **MSAA 4x** on the main scene. It cost ~2.4 ms at the truck when added (16.85 → 19.2 ms) and ~3.9 ms in the heaviest fire scene. The fight frame drops existed before MSAA at the same values; MSAA is not what limits fights.
- **PS2 Travis model (optional).** An offline converter reads the PS2 version's RenderWare 3.7 package, including the PS2 DMA/VIF geometry layout (after librw). The result is 3048 vertices and 4442 triangles against 2133 triangles on the PSP, with 256x256 8-bit textures instead of 4-bit 128 px ones. The PS2 skeleton has 53 nodes: the PSP's 43 in the same order plus 10 finger bones, so the PSP animations drive it. The finger animation comes from the PS2 animation set (147 animations, paired with the PSP set by order). The model is built from the player's own PS2 disc image; without it the PSP Travis is drawn. Only Travis is converted so far. The PS2 version is used as a model reference only; the overall look and brightness follow the PSP version.

### 7.4 Performance on the driver (16–22 Nov)

- **Geometry in CDRAM** (section 4.20): truck 50 → 60 FPS with the flashlight on, fights 44–45 → 58–60 FPS between hits.
- **Profilers left on.** Two per-call profilers (a call counter on every guest call and a call stack in every guest function prelude) had been on in every build for weeks. Turning them off gave −1.2 to −1.4 ms in fights, and the executable shrank from 34.5 to 29.4 MB.
- **Thread priorities.** The fog worker had been created at the lowest priority and was starved, so the game thread built most fog chunks itself. Raising its priority and limiting a per-packet verification step took fight game-code time from ~18.1 to 15.7 ms. A helper thread on CPU2 above audio priority made fights ~1 ms slower, so short-batch helpers stay on CPU1.
- **Four display slots and no live diagnostics** (22 Nov): the fight bench averaged 16.65–16.67 ms (60 FPS) in every phase, with the main core ~90% busy and no margin left. In fights about a third of that core's time is still recompiled game code.
- **Is 60 real?** Checked against the display: 94–96% of flips are one vblank apart. Frame-end-to-flip latency is 27–43 ms. Two latency experiments gave no reliable gain and were closed.
- **The blending ceiling.** A synthetic fill test measured each full-screen blended layer at 960x544 at ~0.65–0.72 ms, regardless of MSAA or texture format; an opaque layer costs 0.12 ms thanks to hidden-surface removal. The fire in one house's shrine is ~6.6 screens of additive layers, so it sits at the hardware's ceiling (~46 FPS). Merging layers made it slower. It stays as the game builds it.
- **CPU reads from CDRAM are slow.** The PS2 Travis face morph read its base vertices back from CDRAM every frame: 5 ms. A cached host copy brought it to ~1.3–1.5 ms.

### 7.5 Polish, loads and movies (23–24 Nov)

From 23 Nov the project moved from frame-rate work to polish and bugs.

- **Loads.** Location changes had become slower than before the driver. Synchronous file reads now go to an I/O thread so the fade thread does not stall, and the old frame is no longer shown after a teleport.
- **Boot.** The game's own splash picture from the disc image replaces a technical text screen, and a loading screen appears during long loads.
- **Menu background movies** play through `sceAvPlayer` from the PMF's own H.264 stream, copied into MP4 without re-encoding (section 4.24).
- **Story movies** are decoded on the Vita's hardware H.264 decoder (`sceAvcdec`) straight from the game's movie stream (section 4.23). Music (ATRAC3) and movie sound (ATRAC3plus) are decoded on the Vita with FFmpeg's LGPL ATRAC decoder. The package therefore needs no pre-converted movie or audio files.
- **Movie timing.** In the first story movie the subtitles ran twice as fast and the picture stuttered. This was fixed in the build that became Beta 1's final archive (vrw283).

### 7.6 Beta 1: a builder that works from the player's disc image (24–25 Nov)

Nothing from the game may be handed out, so testers could not get a ready package. Beta 1 was a PC builder instead:

1. the player supplies their own image of the North American release;
2. the builder checks the executable by hash and refuses anything else (modified images included);
3. it recompiles the game code on the player's PC and links it with our prebuilt runtime library;
4. it produces the Vita package; with an optional PS2 image it also builds the PS2 Travis.

Our Python build steps were compiled to native modules, so the builder shipped no scripts. A package built from the player-side pack was byte-identical to our own build.

Three re-issues, each a lesson in "it works on my machine":

- **fix1:** the build tools had been compiled for the development CPU and used AVX-512. On a tester's Intel CPU the build stopped without an error. The tools now target baseline x86-64, and every archive is scanned for AVX instructions before release.
- **fix2:** VitaShell refused the LiveArea placeholder images. The Vita needs 8-bit palette PNGs.
- **fix3 (build vrw283):** a clean install from scratch showed that some accepted settings lived only in config files on the development console: the FPS bar was on, geometry went to main RAM, and 195 shaders were compiled at first launch (54 s). These are now the defaults in code, and 270 precompiled shader binaries ship inside the executable. Rule: a setting accepted on the development console becomes the code default at once, and nothing counts as verified until it passes a clean install.

fix3 was accepted after a clean install and an hour of story play: saves worked, a package built without a PS2 image worked, the log showed 0 errors, no shader compiles and no crash dumps. The release notes describe the frame rate as "almost always 60, with dips".

### 7.7 After Beta 1: camera, menus and the PS2 version's assets (26–30 Nov)

Everything below was checked on the device on 30 November.

- **Free third-person camera.** Based on the "Modern Controls" camera of PS2 Cam Acolyte by Moonless Formless, taken as the base and extended. The override point is where the game writes the active camera's matrix to the RenderWare camera frame; the player's movement reads that same frame, so it follows our camera. Scripted cameras (cutscenes, the peephole, grabs) stay the game's own: the camera's class is checked by its vtable. On top of the orbit:
  - walls by the zone's collision world, a ceiling limit and a pitch limit;
  - stick inertia (about 0.1 s to full speed, about 0.2 s to stop);
  - the orbit point follows Travis on a critically damped spring, so steps and stairs do not shake the view;
  - after 0.5 s without the stick, the camera eases back behind Travis when he moves;
  - L puts it straight behind him at once, as the game's own L does (a smooth 0.25 s turn was tried and looked worse).
- **Our options inside the game's own menus.** The game builds its menus from XML screens and string tables in its archive. Our code edits the copies the game has just read from the player's image, at run time, so no game data ships. New Game and Extra Options get Camera (Classic / Free), Camera speed (five steps, the game's own slider) and Noise filter (the game's own setting, normally unlocked only after finishing the game). Extra Options is open from the start; its original rows stay locked as before. One menu bug was a font quirk of the game: a text keeps a pointer to the last colour, so a row drawn right after an inactive label read a stale stack colour. Our rows use colours one unit off the game's, which avoids it.
- **The Vita's system language** goes to the game as the PSP's language number.
- **The PS2 version's models.** One pack built on the PC from the player's own PS2 image: Travis and his costumes, "Travis with Alessa", the nurses, Momma, Straight Jacket, Flauros, Ariel and the weapons (54 models). Textures stay palettized. Two lessons from the first device run: the alpha of PS2 textures with an environment map is the reflection mask, not opacity (read as opacity, every model but Travis turned see-through); and a model must be chosen only by texture names unique to it (a cutscene character's glasses switched Travis into another costume).
- **The PS2 version's movies.** Every story movie of the PS2 version is converted to 960×544 H.264 with exactly the PSP movie's picture count, aligned to it by scene cuts, so the PSP sound and subtitles stay in sync. The language versions of the first movie differ only in a few title cards, so only the English one is made (206 MB instead of 476 MB) and plays for every language.

### 7.8 Known issues (30 Nov)

Open in the bug list:

- a crash in the movie player after skipping the publisher logo (recorded 15 Nov);
- the night-vision goggles noticeably lower the frame rate;
- blood decals on the floor flicker and look messy at a distance;
- rare micro-freezes of a fraction of a second (present from the start);
- a white artifact for ~1 s when entering the burning shrine;
- one boss spell effect drops below 30 FPS: up to 17 screens of smoke blending in one frame, an effect designed for hardware with cheap blending (a rebuild of this smoke and of the shrine fire is designed, not built yet);
- story movies are paced unevenly: on average 33 ms a picture, but many pictures stay 17 or 50 ms;
- one distant patch of the street is not hidden by the fog;
- the player sometimes loses the recoil animation after a weapon change or reload (a bug of the original game, the same on the PSP);
- two inventory items sometimes display oddly;

Accepted as they are: mirror rooms (55–57 FPS after one cutscene); the burning shrine (~46 FPS, at the blending limit). A bug of the original game, reproduced faithfully and left for later: the chest lamp's glow lights ~2 frames after the light on the wall, exactly as on the PSP.

### 7.9 Next: open sources and a first-launch install (decided 30 Nov)

The builder was too hard for players, and no tester reported running it. The plan from 30 November:

- **Sources on GitHub under the MIT licence,** in a new repository with a single clean commit. The development history is not published.
- **A prebuilt VPK** in the release. It holds our code and the compiled translation of the game's code, but no game data.
- **First launch builds what it needs from the player's own disc image:**
  - it finds the image in the usual PSP ISO folder;
  - it checks the disc ID and the SHA-256 of the executable (the North American executable is a plain ELF, so no keys or decryption are needed);
  - it relocates the executable in C, a port of our relocation script, and writes it to the app's data folder;
  - it builds the movie table and debug-zone tables from the image and reads game data from the image in place;
  - it shows an install screen with progress and readable errors.
- **Release check:** not a single byte of the game's files may be in the VPK. PS2 Travis and PS2 movies stay optional PC-side tools.
- **Licences:** psprecomp (MIT) and the GPU code (MIT) keep their notices. FFmpeg's ATRAC decoder is LGPL-2.1 and is listed in the README.

Status on 30 Nov: the audit is done and the sources are published under MIT, built from a clean copy that was checked to build on its own. The first-launch installer is not written yet, so the PC builder is still the way to install.

Status on 1 Dec: the prebuilt VPK and the first-launch installer are still not done. Instead the PC builder became a one-click tool (section 7.10), so building from the sources is now as easy as running the old closed builder was.

### 7.10 Beta 2: a one-click builder from the public sources (1 Dec)

A builder that needs Python, Zig and VitaSDK installed by hand loses most players at the first step. Beta 2 makes it one double-click:

- **`BUILD.bat`** downloads the embeddable Python with the `curl` and `tar` that every Windows 10/11 has, checks its SHA-256 and unpacks it into a `tools` folder beside the sources. Nothing is installed and nothing goes to the user's profile.
- **The other tools** are downloaded by the builder itself into the same folder, each pinned by URL and SHA-256: Zig 0.17.1, and the VitaSDK snapshot of 26 September, the very one our release packages are built with (compared file by file with our own toolchain), so a player's executable matches ours. FFmpeg 9.1 comes only when the HD movies are chosen.
- **A window** (Windows Forms from PowerShell, present on every Windows, so nothing extra to download; the embeddable Python has no Tk): the PSP image, required, and the PS2 image, optional, each checked as soon as it is chosen (disc ID and the SHA-256 of the executable, so a patched image is refused before anything runs); boxes for the PS2 version's Travis and weapons, monsters, cutscene characters and HD movies; a live list of what the package will contain; the build log.
- **Three parts with stamps:** the game, the PS2 models and the HD movies are built separately, each with a record of exactly what it was made from. Changing only the PS2 choices rebuilds a one-minute part, not the game. `WHAT_IS_INSIDE.txt` in the result lists what the package holds and which old folders to delete on the console to go back to the PSP models or movies.
- **The free camera and the game's visibility sets.** One of the last fixes before the tag: with the free camera, parts of a room came out black from some angles. The game hides level sectors with RpPVS, whose visibility sets were built for the game's own fixed camera positions. A camera the player moves freely looks where those sets never did, so while the free camera is shown every sector in the view is drawn; the classic camera still uses the game's sets.

The first build a player made from a fresh download of the repository failed. Section 4.25 has the story. After the fix, a package built from a fresh download was installed on a console with every file of the earlier versions removed, and the game ran.

### 7.11 The 60 FPS that did not look like 60 (22 Nov – 15 Dec)

The most instructive bug of the project. The author reported it on 22 November; it was fixed on 15 December, after three public releases had shipped with it. Every counter said 60 FPS. To the author's eyes the animations moved as if at 30.

**What was measured, and why it misled us.** None of the checks measured the complaint itself:

- The frame rate was real: the display showed a new picture at almost every vblank.
- Animations were not slower: a finisher, a run cycle and a cutscene shot took the same time (within about 2%) in videos from 12 November and 25 November.
- The pose changed on every frame, and the animation code interpolates between keys.
- Waiting for the vblank, three display slots instead of four, a higher priority for the display thread: no visible difference.

**How it was explained away.** With every number in order, the AI agent doing the analysis looked for the cause outside the code: tiredness, the habit of a 175 Hz PC monitor, the console's LCD panel, the delay from button to screen, the limits of USB capture. The author went back to the build of 12 November, saw that it was much smoother, and was still told that the logs showed no reason. In the end even the author doubted it, suspected the PS2 model of Travis, and the question was closed as imagined. Nobody else reported it either.

The right suspect had been written down on the very first day: the game's frame times are uneven, while the screen shows them at even intervals. It stayed a note and was never tested on its own.

**The cause.** On 14 December the author insisted again. This time every frame was recorded on the device: the game's step, the CPU and GPU times and the moment of each flip.

- The game takes its time step from its own loop: the clock now minus the clock one frame ago. On this port that loop is uneven. It waits for the render thread, for a free screen slot and for its own vblank, so one step is 16.7 ms and the next is 20.
- The pictures still go to the screen at an even 16.7 ms. The characters therefore moved by 16.7 ms of motion, then by 20, in equal intervals of real time. That is judder at a perfect 60 FPS, and no frame counter can see it. The step's standard deviation was 0.8–1.6 ms.
- The game also never takes a step shorter than 1/60 s. Long frames added time and short ones never gave it back, so the game ran 3–5% fast.
- Separately, the display thread had a lower priority than the sound mixer on the same core. The mixer works for about 6 ms every 21 ms. A vblank inside that block woke the display thread 3–4 ms late, and the next frame started late. The "higher priority" tested in November was still below the mixer's, so that test had proved nothing.

**The fix** is about forty lines:

- The step is a whole number of display periods (16.683 ms): one for each frame, plus the vblanks a picture really stayed on the screen longer, which the display thread counts. The result is kept near the real clock, so the game neither runs away nor falls behind.
- The display thread now has a higher priority than the sound mixer. It only waits and flips, so it takes nothing from the sound.

In an A/B run on the device the standard deviation of the animation step fell from 0.8 ms to 0.00, and frames longer than 20 ms fell from 24 to 5–7 per phase. The author saw the difference at once.

**One more thing became visible.** Since 23 November Travis's shadow had been redrawn only every second frame to save CPU time, and every fourth in a fight. Next to uneven animation nobody noticed; next to smooth animation it lagged. It is now redrawn every frame. One other character's shadow still takes turns, every second frame.

**Lessons.**

- "60 FPS" is three separate claims: a new picture at every vblank, an even interval between pictures, and an even step of game time between them. We had measured the first two.
- When a person sees something the counters deny, the counters are measuring the wrong thing. Ask what else could look like that, and measure it. Tiredness is not a finding.
- If the cause is not found, write "not found". Closing the question as imagined cost three weeks.

### 7.12 0.3.0: more disc images in the builder (15 Dec)

- **The USA PS2 disc** (SLUS-21731) works as well as the European one (SLES-55147). The model pack comes out byte for byte the same from both. The movies do not: the European disc is PAL, 25 pictures a second, and the USA one is NTSC, 29.97, the PSP's own rate. Most of its movies match the PSP's picture for picture; four have shots of a slightly different length and are aligned by anchors, as the European ones are.
- **Modified PSP images** based on the USA version, such as fan translations. The builder used to refuse any image whose executable differed. It now hashes the executable without its data sections. If only data changed (texts, tables), the build goes as usual, because the compiled code is the same. If the code itself changed, the window warns first: our native replacements are tied to addresses in the original program. The boot log names a modified image. Of the translations, only the Russian one has been tested so far.
- **Why not other regions.** Another region is a different build of the game. The recompiler could translate it, but every native replacement and every table we read is bound to an address in the USA executable and would have to be found and checked again.
- **Checks before the release.** An automated tour of the whole game: 221 of 222 points measured, no crash, the same average frame rate as 0.2.1 (59.7 FPS). A full build from a clean copy of the sources with every option on took 12 minutes.

0.3.0 is the last version with new features before 1.0. What follows is bug fixes and performance.

---

## 8. Rules for your own port

1. **Cores.** Your app has CPU0–CPU2. Give the render/submit thread a core of its own (CPU1 for us). Keep the serial guest thread and the helpers on the others. Re-check thread placement in the log after every build; a stale object file can undo an affinity change.
2. **Measure with A/B phases inside one run.** Toggle the mechanism every few hundred frames and compare windows. Everything else (separate runs, sampled timers, busy percentages, serial GPU benches) has a trap we fell into.
3. **Watch the vblank grid.** If your HLE waits for vblank boundaries, a frame is 16.7/33.3/50 ms. Work that crosses a boundary costs a whole extra vblank interval, and savings below the margin are invisible.
4. **PowerVR specifics:**
   - `discard` in a fragment program turns off hidden-surface removal for that draw. Use a program per state variant, and mark truly opaque materials so they skip alpha test and blend.
   - The runtime shader compiler on the device can fail silently and fall back. Grep the boot log for compile and register failures and watch instruction counts.
   - Reading the destination colour in a fragment program works on the hardware, but only programs compiled offline with `psp2cgc` declare it. The form that compiles is a `__nativecolor` entry with `__regformat` input and output.
   - GXM has no constant blend factor. Constant-alpha blending has to come from the shader.
   - Never GPU-write memory not mapped with `sceGxmMapMemory`.
   - Texture REPEAT needs real power-of-two textures. Emulating wrap with `frac()` in the shader makes every sample a dependent read.
5. **Don't replay the PSP's pass chain at 2x.** Full-screen copies, conversions and composites cost 1.5–4.5 ms each at 960x544. Fold them, or keep effect buffers at PSP resolution and composite them.
6. **Find feedback reads.** When the game reads a buffer it drew this frame, a naive translator calls `sceGxmFinish` mid-frame. In our case a high brightness setting made the game draw the frame onto itself, with 3–5 Finishes per frame and 31 → 21 FPS.
7. **Memory.**
   - Separate your own large buffers from the game heap. Use `sceKernelAllocMemBlock`, never per-file malloc of MBs.
   - Don't allocate a dead renderer's pools.
   - Print `size_user` as signed.
   - DRAM misses cost ~270 ns on any memory type.
8. **64-bit safety, from day one.** Game/RW data hold 32-bit pointers and offsets. Native code should parse loaded data into its own structs and never index raw PSP memory images. Then an arm64/x64 build needs no layout changes. (PC and Android ports are planned.)
9. **Resolution and aspect independence.**
   - Use logical targets × scale, and no pixel constants such as 480x272 coordinates, PSP viewports or fixed scissors.
   - Anchor the UI to edges.
   - Cull with the real frustum, because a wider aspect reveals culled geometry.
   - Leave an MSAA hook in the backend.
10. **A thin platform layer.** Render backend, shaders, audio, input, files, threads/timers, saves and video go behind one interface. Core logic never calls `sce*` directly.
11. **Port subsystems, not functions.** One-function ports through the guest ABI rarely move the frame. No single guest function exceeded 2.6% of samples in our game. Choose the largest inclusive subtree and replace it whole.
12. **Record before you rewrite.** Build the recorder and the scripted stand first, then write the replacement against recorded device data.
13. **Use the decompiler to understand, not as a source.** Ghidra-style pseudocode found in minutes the flashlight structure we had failed to infer from GE dumps. Its signatures and types are guesses (see 4.8), so verify fields numerically.
14. **Check libc/libm first.** Software `sqrtf`, string functions and memcpy inside recompiled code sit on every hot path and are trivial to replace.
15. **Keep diagnostics out of measurements.** Per-second log reports, pixel readbacks and linear-scan debug tables all showed up as "game cost" at some point.
16. **Check the step of game time, not only the frame rate.** If the game takes its time step from its own loop while the display flips evenly, motion judders at a steady 60 FPS. Log the step next to the flip times, and tie the step to the display (section 7.11).

---


## 9. Workflow notes (AI-assisted development)

Briefly and honestly: most of the code in this project was written by AI coding agents. Device testing, the rules and the decision on every result were done by a person (see the README).

- **Roles.**
  - An OpenAI Codex agent did much of the early GE/GXM bring-up and coherence work, and later bounded tasks and code reviews.
  - From mid-October, Claude (Anthropic) acted as architect and lead. It kept a single binding list of architecture decisions and a coordination journal.
  - A full-project audit by a separate model in early November found several items nobody had acted on: vblank quantisation, the memory-model tax, unnecessary Finish waits and diagnostics left in production.
- **What worked:**
  - Fresh agents with a compact, self-contained brief per stage (files, rules, exact task, proof command), instead of resuming agents with huge contexts.
  - Writing every agreed plan, agent result and target number to the project memory immediately. Context compaction otherwise drops them, and old findings resurface as "new".
  - Parallel agents on disjoint subsystems, with a shadow-mode proof. The physics port (six agents) is the example.
  - A script that checks every new piece of code for emulation patterns (guest memory reads, MIPS registers, guest fallbacks, GE/GU use) before it is called native.
- **What did not:**
  - Agents re-proposing experiments already rejected in the git history.
  - Agents sizing work from inflated profiles.
  - Agents treating host tests on invented fixtures as proof.
  - Agents promising data from recorders that did not exist yet.
  - Agents writing visually unverified approximations.
  - Agents explaining away what the person testing could see, because the counters they had looked fine (section 7.11).
  - Gain estimates given before every part of the frame had its own log line. Three such estimates in one day were all too optimistic.

  Repeated work is expensive in agent time as well as device time, so checking the history first (section 4.12) pays for itself.
- **Machine hygiene.**
  - Run one heavy job at a time: builds, test suites, full-history scans.
  - Keep mass file operations (unpacking, deleting thousands of old builds, creating worktrees) outside the folder an IDE has open. IDE file watchers and git auto-detection rescanning dozens of nested worktrees caused repeated lock-ups.
  - Old build folders pile up fast. Keep the last few builds and the current cache seeds, and resolve junctions before deleting anything.
- **Build caching.**
  - Keep separate cache chains for normal and diagnostic builds. Diagnostic call-stack builds change every batch prelude and force a full ~140-part rebuild.
  - Make sure header changes invalidate every object that includes them.
  - Keep profiler switches out of the default build profile (section 7.4).
- **Device time is the scarcest resource.** All testing happens on a real console. A full automated tour takes 1–2 hours. Builds that change only tooling ride along with the next performance build, and each device run checks one question in a few minutes where possible.

---

## 10. Legal and distribution

- **Status.** This is an unofficial fan project. It is not affiliated with or endorsed by the rights holder of the game. The game title is used only for identification.
- **What is published.** Only our own code: the runtime and HLE, the VRW driver and GXM backend, native subsystems, the recompiler integration, tools and the documentation. The repository holds no game files and no generated code. The development history is not published, because it contained generated code and machine-specific data.
- **What is never published:** decompiled pseudocode, assets, text, movies, audio, keys, or data tables extracted from the game. The repository also never holds game code, original or recompiled.
- **Encryption does not make it shippable.** Shipping the recompiled game encrypted was considered and rejected: the key ships with it.
- **How the model evolved:**
  1. *Plan (early November):* a builder on the player's PC makes the whole Vita package from the player's own disc image.
  2. *Beta 1 (25 November):* that builder, with our runtime prebuilt and the game code recompiled on the player's PC (section 7.6). Supported image: the North American release only, checked by hash.
  3. *Decided on 30 November:* sources on GitHub under MIT. The release VPK is prebuilt and contains our code and the compiled translation of the game's code, but no game data. On first launch it builds the rest from the player's own disc image (section 7.9). Optional PS2-based upgrades (Travis model, movies) stay PC-side tools that read the player's own PS2 image.
- **Before release,** all native code is audited for constants or tables copied from the game, and those move into extraction from the image. Each supported image variant needs a boot-to-first-location test.
- **Native-only makes this cleaner.** The more of the game runs as native subsystems over the original data, the less of the shipped binary derives from the game's code.
- **Announcements.** A first announcement with a gameplay video came on 12 November. Beta 1 followed on 25 November. Announcements carry an honest list of what works and what does not, and no dates.

---

## 11. Appendix: glossary of internal names

| Name | Meaning |
|---|---|
| guest | The recompiled PSP game code and its emulated CPU/memory state |
| token | The lock that serialises guest threads, as on the PSP's single CPU |
| HLE | Our C implementations of PSP firmware calls, dispatched by NID |
| GE | The PSP graphics engine; "GE list" = its command stream in guest RAM |
| PRIM front / render worker | Generation-1 translation: per-draw GE state capture on the guest thread, re-decode and GXM submit on CPU1 |
| ngu / ngx | Generation-2 translation: libgu calls captured as records (ngu) and executed on GXM (ngx) |
| F1–F4, G, M | Native rewrite plan: renderer, effects, physics, characters/logic, flashlight on GPU (inside F1), movies/menus. F1 was superseded by VRW |
| VRW | Our Vita RenderWare driver: game adapter, common core and GXM backend (section 7) |
| n0 | The last pre-driver build, used as the reference when the driver was brought up |
| adapter | C code that reads or writes the game's objects in guest memory; not counted as native |
| CDRAM / LPDDR | The Vita's video memory / main memory. GPU-read data belongs in CDRAM |
| `.shrec` / `.shsim` | Device recordings for the renderer and for effects/physics/characters |
| stand / bench | The scripted on-device executor that drives the game into states and records them |
| truck scene | The opening road scene; the project's fixed benchmark |
| A/B phases | Alternating a mechanism on/off every N frames inside one run |
| Beta 1, fix1–fix3 | The builder-based test release of 25 November and its three re-issues; fix3 = build vrw283 |

*Revision of 30 November 2026.*
