# What 1.0 covers

The front page is the [README](../README.md). This page is the precise version: what 1.0 has been built and tested on, what it does not claim, and every figure on file with the machine it came from.

> **Status: 1.0.** Built and tested on Windows x64: the model asset and importer, the CPU and GPU
> backends with their schedulers, save and restore, shared prefixes (CPU backend only in 1.0; 1.4 adds the prefix cache on the GPU backend), the
> determinism self-check, the Blueprint surface, the editor tools, the Unreal Insights
> instrumentation, and the example project, which has been built, run and packaged. What 1.0 does not claim is listed under
> *Known limitations* in [CHANGELOG.md](../CHANGELOG.md).

## The guarantees, precisely

What 1.0 provides:

1. **Deterministic on-device inference within a frame budget.** On the CPU backend the plugin owns
   the memory the runtime needs (on the GPU backend, SuperSLM allocates device memory per sequence),
   and on both it schedules the work against the engine's frame. On the CPU backend, the same
   request produces the same tokens however the work was sliced and however many frames it took;
   this is verified on Windows x64. GPU determinism is a property of each device, and 1.0 does not
   claim it.
2. **Engine-owned memory.** On the CPU backend the plugin sizes and owns the KV pool and the
   workspaces when you configure it, and, provided each lifecycle handle is released
   (`ReleaseLifecycleOpHandle`), nothing the plugin keeps grows while requests run. What it does
   allocate per request is small bookkeeping, freed when the request completes or its handle is
   released (see [ARCHITECTURE.md](ARCHITECTURE.md#memory) for the exact list).
3. **Two backends, each with its own scheduler.** The CPU backend runs inference on plugin-owned
   worker threads, never on the game thread; each token's finish is spread over the engine's task
   workers (`FinishParallelTasks`, default 4). The GPU backend (D3D12) slices each token into a
   caller-set number of whole layers per tick: at 4 layers on an RTX 2080 SUPER with the 0.5B
   model, a slice measured about 2 ms (see [Measured](#measured)). The Load node, a default
   query and the example project run a whole token per tick.
4. **Specialization by adapter.** A base model stays resident and a sequence is re-pointed to a
   different adapter between requests. A specialist merged into its own `.sslm` file is the
   supported alternative, and the plugin loads either form.
5. **A cooked `.sslm` model asset.** Import validates the whole artifact in the editor, so a
   corrupt or unsupported file fails there and never reaches a running game. On Windows the cooked
   asset is designed to be memory-mapped rather than copied onto the heap.
6. **A determinism self-check** you can run in the editor or in a packaged build, because the
   device that matters is your player's. It reports *Verified*, *Diverged* or *Not Yet Run* per
   backend, and states exactly what it covered. In 1.0 it gives a verdict only for the example
   model, and only on the CPU: another model reads *Not Yet Run* on the CPU, and the GPU verdict is
   always withheld.
7. **Editor tooling and Unreal Insights instrumentation:** trace channels, timing scopes,
   counters and bookmarks on both backends.

The product tier is **0.5B to 1.5B parameters**. A game has little VRAM and frame time to spare,
and that is the range this plugin is built for. Every performance figure published here is for the
0.5B example model, except the GPU backend's model-upload rate behind its load-time bound (142 MB/s),
which was measured loading the 1.5B model on the maintainer's machine (AMD Ryzen 9 3950X, NVIDIA RTX
2080 SUPER); the tests also run a 1.5B model.

## The GPU claim: frame cost, not speed

What the GPU backend buys over the CPU backend is CPU time: inference runs on the GPU in slices of whole layers. At 4 layers per slice on an RTX 2080 SUPER with the 0.5B model, a slice measured about 2 ms.

From 1.4, prompts are read several tokens per pass, so they take fewer frames, and the plugin plans each frame's
GPU work within the budget you set. GPU frame timing is measured and reported, not certified to the frame: a card
that slows down under sustained load can run over a small budget for a stretch (see
[Multi-row GPU passes](ARCHITECTURE.md#multi-row-gpu-passes)).

The per-slice GPU times on file, with and without the engine rendering, are under
[Measured](#measured).

## Not a 1.0 claim: the MCP toolset

The repository also carries a second, separate plugin, `SuperSLMUnrealMCP`, through which an AI
agent can, over MCP, describe a model, run the conversion pre-check, inspect a sequence, report the
determinism self-check's prior runs, and run schema-constrained inference with a local model whose
results are written into data table rows as undoable edits. It ships **disabled by default, marked beta and experimental,
and it is not a 1.0 claim.** It builds against the engine's Experimental ToolsetRegistry plugin,
and an MCP client reaches its tools through the engine's Experimental ModelContextProtocol plugin,
which you enable in your project. In practice both mean a source-built engine.

## Platforms

| Platform | 1.0 status |
|---|---|
| **Windows x64**, CPU backend | Supported and verified. |
| **Windows x64**, GPU backend (D3D12) | Supported. Its determinism is not claimed in 1.0: GPU determinism is per device, and in 1.0 the self-check's GPU verdict is always withheld (recorded in the report, *Not Yet Run* on every public surface). A later release shows it. SuperSLM's GPU certification covers the NVIDIA RTX 2080 SUPER and the AMD Radeon RX 7900 XTX. Its multi-row passes, which 1.4 uses, are certified on the AMD Radeon RX 7900 XT. On an NVIDIA RTX 5060 they gave the same tokens as SuperSLM's reference, but its timing is not certified. |
| **Linux x64**, **macOS (Apple Silicon)** | Share the same sources, **not verified**: neither has been built or tested as an Unreal plugin. The GPU backend is Windows-only. |

- **Unreal Engine 5.9** from 1.6.0. Earlier versions, and the results on this page, are for 5.8.
- The GPU backend runs its own D3D12 device, separate from the engine's renderer, and loads its
  compute shaders from the plugin's own directory.
- From 1.2.0 the GPU backend's tests also pass on an AMD Radeon RX 7900 XTX, without a renderer.
  On that card and driver (32.0.23033.1002) the packaged example's rendering hangs the GPU even
  with no model loaded, so running the GPU backend beside Unreal's renderer there is not certified
  ([PAGING.md](PAGING.md#9-gpu-pool-size-and-the-amd-card)).
- The GPU backend has been run in a source-built engine's editor and in a packaged Development
  build. In an installed (launcher) engine's editor it has
  not been run.

## Relationship to SuperSLM

SuperSLM is the engine-agnostic runtime. It owns the `.sslm` format, the converter, the inference
kernels, constrained decoding and the determinism guarantee, and it builds and tests without
Unreal. This plugin depends on SuperSLM; SuperSLM never depends on the plugin.

**The plugin compiles SuperSLM's sources with the engine's own toolchain, at a pinned release
tag.** The sources are vendored, unmodified, under `Plugins/SuperSLMUnreal/Source/ThirdParty/SuperSLM/`.
`VENDORED_VERSION.txt` there names the tag and commit, and a manifest records every file's hash.
Nothing is downloaded at build time and no prebuilt SuperSLM library is used. Because the plugin
builds against SuperSLM's C++ headers as well as its C ABI, a change of pin is a deliberate plugin
change, not a drop-in upgrade.

**1.0 vendors SuperSLM `v1.9.0`** (commit `d870d27`).

For the runtime's internals (the C ABI, the artifact format, the converter, and how determinism
is achieved), see the [SuperSLM repository](https://github.com/dansupergameprogrammer/SuperSLM).
These docs do not repeat them.

## Getting a model

**The example model.** Each release attaches one ready-to-use model artifact to its GitHub
release: **Qwen2.5-0.5B-Instruct**, converted with SuperSLM at a context length of 4096, with two
JSON schemas (`potion_shop_order` and `prompt_result`) added to its schema section by a tool that
is not published, so the file cannot be rebuilt from this repository. It is
what the example project and the self-check's shipped reference use. It is a release asset, not a
file in this repository, so clones stay small.

| Release asset | |
|---|---|
| File name | `qwen2.5-0.5b-instruct-cap4096.sslm` |
| Size | 510,316,184 bytes |
| SHA-256 | `9ccf7e378bbe47aa0ffd3810aa82875926cbe51af1bdfa08393c3fae657463da` |
| License | Apache-2.0, the source checkpoint's license, as its model card states |
| Attribution | Qwen2.5-0.5B-Instruct by the Qwen team (Alibaba Cloud), Apache-2.0; converted and quantized (modified) by this project |

**Your own models.** Beyond that one example, no pre-converted models are distributed, and none
are planned. A converted artifact is a derivative of its source checkpoint and carries that
checkpoint's license, so the supported path is: **obtain a checkpoint yourself, convert it locally
with SuperSLM's converter, and import the `.sslm`.** Any checkpoint the converter accepts imports
through the same path; the plugin is not tied to one model. See
[ASSETS_AND_IMPORT.md](ASSETS_AND_IMPORT.md).

## Scheduling costs are configuration, measured on one machine

The CPU scheduler sizes each worker job from fixed per-unit costs (milliseconds per layer, per
prompt token, per token finish, and per lifecycle operation) rather than from a live estimate, so
the job size is predictable. The shipped defaults are two measured profiles, one per CPU decode
mode, from per-call captures on one machine, an AMD Ryzen 9 3950X, with the 0.5B example model:
`LayerCostMs` is 1.397 with decode threading off and 0.906 with `bParallelDecode` on, and the other
twelve fields are listed in [ARCHITECTURE.md](ARCHITECTURE.md#the-cpu-backend). They are reasonable
starting costs, not certified ones. Layers timed alone have read lower than layers run inside a
real job; the job ledger reports both the planned and the measured time of every job.

The `SuperSLM.EstimateCosts` console command measures these costs on your own hardware and prints
them as an estimate that is not verified; with `--write-ini` the next `Configure()` uses them for a
matching model, decode mode and task count. An under-priced cost makes jobs overrun their CPU
budget; an over-priced one only lowers throughput.

**Known item: the mode-1 `LayerCostMs` reads optimistic in a running game.** This affects a game
that turns threaded decode on. In the example query's in-game timing (packaged Development build,
the AMD Ryzen 9 3950X, 60 fps cap, three threading-off and three threading-on runs interleaved),
the worker's decode jobs had a median of about 33.5 ms with threaded decode on, against about 42 to
44 ms off, and the jobs delivered later than planned rose from 34 to about 66 per answer, while the
frame rate held at 60. A late job is counted as a hitch and applied on the first later frame at
which it exists; nothing is reordered. The mode-1 `LayerCostMs` is to be re-measured on that
machine at its next calibration; no replacement value exists yet. A project can measure its own
with `SuperSLM.EstimateCosts`.

## Measured

Every figure here is a measurement, or computed where marked, with the machine it came from.

| What | Result | Where |
|---|---|---|
| Determinism self-check, CPU | *Verified* at SuperSLM `v1.9.0` (1.0), at `v1.13.1` (1.2) and at `v1.15.0` (1.3, with the prefix cache off and again with it serving a cooked set), in a packaged Windows Development build of the example | AMD Ryzen 9 3950X CPU, Windows x64 |
| Prefix cache, restore of a cooked 128-token prefix, 1.3 | 0.92 to 1.01 ms of worker time (10 restores); the prefix holds 768 KiB. Building it by prefill instead: about 15.5 ms per token timed alone | Packaged Windows Development build of the example, AMD Ryzen 9 3950X, at SuperSLM 1.14.0's engine (1.15.0 does not change prefill or prefix restore) |
| Prefix cache, game-thread tick while 10 cooked prefixes load, 1.3 | at most 0.24 ms (3,828 ticks) | Packaged Windows Development build of the example, AMD Ryzen 9 3950X |
| Prefix cache on the GPU backend, packaged game, 1.4 | 10 cooked 128-token prefixes all served from the cooked set, no prefill, the same tokens as building them; at a budget of five, re-entering the level served 5 from memory and the 5 evicted from the cooked set; with the disk tier on, a second run served all 10 from disk with the same tokens. Game thread's time in the GPU backend's tick at most 0.18 ms (2,269 ticks) | Packaged Windows Development build of the example, AMD Radeon RX 7900 XT, 0.5B model |
| Determinism self-check, GPU | Withheld: in 1.0 the GPU verdict is always withheld (recorded in the report, shown as *Not Yet Run*); a later release shows it | |
| GPU device-resident head, VRAM per mapped 0.5B model | 137,353,728 B requested buffers (a lower bound on what the driver occupies) | Computed from the model's shape (not a measurement); SuperSLM measured 137,433,088 B on the RTX 2080 SUPER |
| GPU time per slice, 4 layers per slice | Below the table | NVIDIA RTX 2080 SUPER, 0.5B example model |
| Cooked-load heap growth for a memory-mapped model, packaged Windows build | 108,418 bytes peak net allocation while mapping the 510,316,184-byte example model (0.02 %) | Packaged Windows Development build of the example, AMD Ryzen 9 3950X |
| Example query (extraction plus reply), start to answer, CPU backend, 60 fps cap, 1.2 | 238, 250 and 256 frames; 3,966, 4,166 and 4,266 ms over three runs. Prompt time (generation start to first token): extraction 883 to 900 ms, reply 1,583 to 1,767 ms. Game-thread tick at most 0.067 ms | Packaged Windows Development build of the example, AMD Ryzen 9 3950X |
| Example query (extraction plus reply), start to answer, CPU backend with threaded generation (`bParallelDecode`, `FinishParallelTasks` 4), 60 fps cap, 1.2 | 217, 218 and 218 frames; 3,616 to 3,632 ms over three runs, interleaved with three threading-off runs (222 to 240 frames, 3,699 to 3,999 ms). Generation of the 33 tokens after each first token: 1,166 to 1,182 ms on, 1,449 to 1,516 ms off. Prompt time unchanged within the off runs' spread. Game-thread tick at most 0.067 ms in both modes | Packaged Windows Development build of the example, AMD Ryzen 9 3950X |
| Example query, CPU backend, 60 fps cap, 1.0 | 579 frames, 9,649 ms; prompt reading about 43.6 ms per prompt token (2,083 ms extraction, 4,133 ms reply) | Same machine and build type |
| Example query (extraction plus reply), start to answer, GPU backend at 4 layers per slice, 60 fps cap | 946 to 949 frames, 15,766 to 15,816 ms over three runs at 1.2; 946 frames, about 15,766 ms at 1.0 | Packaged Windows Development build of the example, NVIDIA RTX 2080 SUPER |

The tokens are identical at 1.0 and 1.2 (token digest `f4c2c2a9…2e64c1` in every run). 1.0's table
also gave "about 7.0 tokens per second"; that reading is withdrawn. It is the last value of a
one-second window, and the reply decodes in under a second, so it is roughly the reply's token
count, not a rate.

**GPU time per slice.** Measured on one RTX 2080 SUPER at 4 layers per slice (the example
project's setting at 1.2): the
median GPU slice takes 1.36 ms with nothing else on the GPU (1.0). With the example scene
rendering at 60 frames per second, the measured slice span has a median of 5.38 ms at 1.0 and
3.35 to 3.67 ms at 1.2 (three runs).

The example query reads 123 prompt tokens (41 for the order; 82 for the reply, which includes the
order's 28) and generates 35 (28 for the order, 7 for the reply including its stop token): 157 forward
passes, which is the whole-token run's GPU dispatch count. At 1.2 it was also timed at other slice
sizes, in the same packaged Development build at the 60 fps cap, three runs each, with the same tokens
in every run:

| Layers per frame | Frames to answer | Start to answer | Slice span median, scene rendering |
|---|---|---|---|
| 4 (the example's setting at 1.2) | 946 to 949 | 15,766 to 15,816 ms | 3.35 to 3.67 ms |
| 8 | 481 | 8,001 to 9,171 ms | 3.84 to 3.88 ms |
| 12 | 326 | 5,417 ms | 4.23 to 4.94 ms |
| 24, whole token (one call per frame; the example's setting after 1.2, Unreleased) | 171 | 2,834 ms | 6.56 to 6.58 ms |

The GPU backend issues one slice per frame, so frames to answer scale with 24 divided by the layers
per frame, and at 60 frames per second it handles at most 60 × layers ÷ 24 tokens per second: 10, 20,
30 and 60 at 4, 8, 12 and 24 layers, which is what each setting reached in generation. The 8-layer run at 9,171 ms took the same 481 frames at a lower frame rate.
That span includes time the GPU spent on the scene's own rendering while the slice ran, so it is an
upper bound on the slice's own cost. In the editor, with its viewport rendering, the median at 4
layers was 1.98 ms.

A caller who configures the GPU backend directly sets the slice size (`DispatchBudget` is
required). The Blueprint Load node, a default query and the example project run a whole token per
tick. At that setting the example answered in 2,834 ms, 171 frames, which is the 60 fps cap's rate
over the query; per-frame times were not recorded in those runs. Heavier scenes can set 4 to 12
layers per slice.

