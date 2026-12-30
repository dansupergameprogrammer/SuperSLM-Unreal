# SuperSLM for Unreal Engine

**A deterministic language model that runs inside your game.** SuperSLM-Unreal is the Unreal
Engine 5.9 reference implementation of [SuperSLM](https://github.com/dansupergameprogrammer/SuperSLM),
a small-language-model runtime written for games. The model runs on the player's own machine, off
the game thread, and gives the same answer to the same prompt every time.

It needs no server, API key or internet connection. The model ships with your game as an Unreal
asset, and the plugin schedules its work around your frame.

> **Experimental pre-release for Unreal Engine 5.9.** This version needs UE 5.9 and does not build on 5.8. For 5.8, use
> [v1.5.2](https://github.com/dansupergameprogrammer/SuperSLM-Unreal/releases/tag/v1.5.2). It has had a short editor test run on UE 5.9 on Windows x64 and no Shipping, packaging or rendering test there.

> **Status: 1.6.0, unreleased.** In development on a pre-release SuperSLM (the 1.20.0 candidate): adapters load on
> a model file that gained tokenizer or schema sections, the GPU reads a prompt after an adopted prefix several
> tokens per pass, and the Load node takes a GPU context cap and restore headroom. The latest release is 1.5.2,
> built and tested on Windows x64. 1.5.2 reads prompts faster on Windows CPUs with
> AVX-512 and builds with shared precompiled headers off. 1.5.1 gives the GPU backend's first launch after
> an install the time it needs to build its shaders. 1.5 moved to SuperSLM 1.19, added JSON arrays
> to schemas, and made a schema-bound generation that finishes its JSON document end cleanly: it completes, and
> `GetLastDecodeOutcome` reads `ESuperSLMDecodeOutcome::SchemaComplete`. 1.4 added reading prompts on the GPU several tokens
> per pass and brought `Exact` skip-ahead to the GPU backend
> ([Multi-row GPU passes](docs/ARCHITECTURE.md#multi-row-gpu-passes)), brought the prefix cache to the GPU
> backend, measured the GPU's cost per token when a model loads, and removed `Canonical` skip-ahead. 1.3 added a prefix cache with cooked prefix sets
> ([The prefix cache](docs/ARCHITECTURE.md#the-prefix-cache)) and skip-ahead for schema-bound generations
> on the CPU backend ([Skip-ahead](docs/ARCHITECTURE.md#skip-ahead-for-schema-bound-generations)). 1.2 added an optional shared page pool for sequence memory
> ([Paging](docs/PAGING.md)). Performance tuning is the
> current focus: expect generation to take many frames, and measure on your own target hardware before
> you design around it. What 1.0 covers and does not cover is in [What 1.0 covers](docs/STATUS.md);
> the [changelog](CHANGELOG.md) has what changed since.

---

## What it is for

- **Understanding what the player says.** Turn typed or transcribed player input into structured
  data your game can act on: a shopkeeper that recognises *"two health potions, please"* as a
  purchase of two health potions.
- **In-character dialogue,** generated in-engine on demand.
- **Long shared context without the wait.** A prompt prefix that many requests share can be built
  once in the editor, cooked into the game, and restored in about a millisecond instead of being
  read again token by token.
- **Several specialised characters from one model,** by giving each its own LoRA adapter.
- **Reproducible AI.** The same input gives the same output, so an AI moment can be reproduced in a
  replay, a bug report or an automated test.

## Features

### Schema-constrained generation

Give the model a JSON schema and its output is guaranteed to fit it. Each candidate token is checked
against the schema before it is chosen, so the result contains the keys you declared, in the order
you declared them, with enum values from your own lists. It parses whenever generation finishes
within its token budget, so your code can read the answer directly rather than validating and
retrying.

Schemas are compiled into the model file ahead of time and selected by name per request. At the
current SuperSLM version they support objects with required keys in a fixed order, enums, booleans
and free-text strings. Constrained output is exactly as deterministic as free text. See
[Assets and Import](docs/ASSETS_AND_IMPORT.md#schemas).

### Skip-ahead for schema-bound output

Where a schema allows only one text (the rest of a key name, a quote, a closing brace), skip-ahead
writes that stretch in one batched pass instead of one decode per token. It is set per generation and
off by default. Its one mode, **Exact**, writes exactly the tokens the model would have written, and
saves the same state. The plugin guesses the next tokens from the schema's earlier finished
generations, and SuperSLM keeps only the guesses the model confirms. A wrong guess costs time, never a
different token. It runs on the CPU backend and, new in 1.4, on the GPU backend's one-call path. 1.3's
second mode, `Canonical`, is removed: it changed the tokens, and C++ that names it no longer
compiles: use `Exact` or `Off`.

On the example's potion-shop order (41 prompt tokens, 28 generated; AMD Ryzen 9 3950X, 0.5B model,
one thread), SuperSLM measured generation at 1,257 ms in 1.2 and 921 ms in 1.3 with skip-ahead off.
Timed beside the skip-ahead runs, off took 897 ms and Exact 604 ms. The first step needs nothing from you:
1.3's engine scores only the tokens a bound schema allows, with the same tokens, on every
schema-bound CPU generation. Over 20 other orders, Exact took 12,878 ms against 16,676 ms off,
1.3 times faster in total, with one order slower; it gains when most guesses are right, and is about
even with threaded decode on. See [Skip-ahead](docs/ARCHITECTURE.md#skip-ahead-for-schema-bound-generations).

### Multi-row GPU passes (new in 1.4)

The GPU backend now reads a prompt in passes of up to 8 tokens instead of one at a time, still within
the GPU time per frame you set. With a 0.5B model on an AMD Radeon RX 7900 XT, a prompt that took 123
frames to read one token at a time took 47 on the one-call path, at the default budget of one
token's GPU cost per frame. On the one-call path, `Exact` skip-ahead checks its guesses the same
way, several tokens in one pass. The tokens are the same as one at a time, and `bGpuMultiRow = false` turns it off.

What `Exact` gains on the GPU depends on the setup and the budget, and it can be a loss. With four
agents writing 84 tokens on that card: one call at the default budget went from 48.4 to 62.2 tokens per
second, and one call at 2 ms per frame from 19.9 to 38.5; mixed one-call and composed agents at the default
budget went from 24.0 down to 20.1 (all tokens per second, the 0.5B model, one card, one workload). On the
composed path `Exact` runs as `Off`. Measure on your own hardware.

When a GPU model loads, the plugin times a few tokens on the player's card and sizes each frame's work
from that, unless you set the cost yourself. See
[Multi-row GPU passes](docs/ARCHITECTURE.md#multi-row-gpu-passes).

### Prefix cache and cooked prefix sets (new in 1.3)

Ask for a prompt prefix by its tokens and schema, and the cache serves it from memory, from a prefix
set cooked into the game, or from disk, and builds it by prefill only when none has it. The tokens
that follow are the same whichever served it. A **prefix set** is an asset: list its entries by text
or token ids, run **Build Prefixes** from its right-click menu (it builds in the background, with
progress and Cancel), and the cook warns by name about any entry that is out of date. The cache has
its own memory budget, evicts the least recently used prefix nothing is using, holds nested prefixes
on their parent's pages, and can warm or drop prefixes at a level load.

Restoring a cooked 128-token prefix took about 1 ms of worker time (0.92 to 1.01 ms), where
building it by prefill takes about 2 s; the game thread's tick stayed at or under 0.24 ms while 10
cooked prefixes loaded (packaged Development build, AMD Ryzen 9 3950X, 0.5B model). Turned on in
C++: `PrefixCacheBudgetBytes` on the CPU backend, and from 1.4 `ConfigurePrefixCache` on the GPU
backend for pooled sequences, where the game thread's tick stayed at or under 0.18 ms while 10
cooked prefixes loaded (packaged Development build, AMD Radeon RX 7900 XT). See
[The prefix cache](docs/ARCHITECTURE.md#the-prefix-cache).

### Runtime-switchable LoRA adapters

Keep one base model loaded and switch a LoRA adapter onto it at runtime, per sequence, so different
characters can use different adapters on the same base model at the same time. Adapters are
converted from standard PEFT LoRA checkpoints with SuperSLM's tools and validated against their base
model at import. A switch takes effect between tokens. In SuperSLM's own measurement (1.5B model,
RTX 2080 SUPER), switching an adapter took 0.128 s, against 7.52 s to reload a model with the
adapter merged in. A LoRA merged into its own `.sslm` file is also supported. See
[Assets and Import](docs/ASSETS_AND_IMPORT.md#adapters).

### Off the game thread, on CPU or GPU

The **CPU backend** runs inference on the plugin's own worker threads and sizes each job to a time
budget you set. The **GPU backend** (D3D12, Windows) splits each token into slices of whole
transformer layers and issues a set number of layers per frame, so you decide how much GPU work a
frame carries. By default it runs a whole token per frame. Neither backend runs inference on the game thread.

### Deterministic

SuperSLM computes in integers. On the CPU backend, the same model, prompt and settings produce the
same tokens every time, however the work was sliced and however many frames it took. The plugin
includes a determinism self-check that runs in the editor or a packaged build and reports what it
verified. GPU determinism depends on the device and is not claimed. See
[Determinism](docs/DETERMINISM.md).

### Built for shipping

- **Fixed memory.** The model's working memory is sized when you configure the plugin, and nothing
  the plugin keeps grows while requests run. A cooked model is memory-mapped rather than copied into
  the heap.
- **Models are assets.** A `.sslm` file imports through the Content Browser and is fully validated
  there, so a corrupt or unsupported file fails in the editor with a reason.
- **Conversation state.** Save and restore a sequence, share one long prompt prefix across many
  sequences, and cache or cook prefixes so they are restored rather than recomputed (on the GPU, from 1.4, with the
  shared page pool).
- **Blueprint and C++.** Latent Blueprint nodes for loading and querying, and a full C++ API.
- **Profiling.** Unreal Insights trace channels, timing scopes and counters on both backends.

## The example: a potion shop

`ExampleProject` is a small potion shop. You type what you would say at the counter, and the model
does two things with it. First it records your order against the shop's schema, for example:

```json
{ "intent": "buy", "item": "health_potion", "quantity": "two", "polite": true }
```

`intent` can only be `buy`, `sell`, `ask_price`, `haggle` or `leave`, and `item` only something the
shop stocks. Then the shopkeeper answers in one short sentence, in character, knowing what you
ordered. Both run across frames while the scene renders, on the backend you choose. The example is
plain C++ over the public API: [`ExampleProject/Source/ExampleProject`](ExampleProject/Source/ExampleProject).

## Requirements

- Unreal Engine 5.9.
- Windows x64. Linux x64 and macOS share the sources but have not been built or tested.
- A C++ project and the Visual Studio toolchain UE 5.9 requires. The plugin compiles from source.
- The Windows SDK's DirectX Shader Compiler (`dxc.exe`), used to build the GPU shaders.
- For the GPU backend, a D3D12 GPU.
- A model of 0.5B to 1.5B parameters, the range the plugin is designed for.

## Quick start

1. **Install.** Copy [`Plugins/SuperSLMUnreal`](Plugins/SuperSLMUnreal) into your project's
   `Plugins/` folder, regenerate project files and build.
2. **Get a model.** See [Models](#models) below.
3. **Import.** Drag the `.sslm` file into the Content Browser.
4. **Query it.** In Blueprint: **Load SuperSLM Model**, then **Create Query**, **Begin Query** with
   your prompt, and **Tick Query** once per frame until it finishes.

The same in C++, once the model is loaded:

```cpp
FString Error;
Query = USuperSLMQuery::CreateQuery(this, Model, Error);   // keep Query in a UPROPERTY

FSuperSLMQueryConfig Config;
Config.Backend = ESuperSLMBackendBP::GPU;      // or CPU
Config.FrameBudgetLayers = 0;                  // 0 (the default): a whole token per frame
Config.StopTokenIds = { 151645, 151643 };      // end of turn / end of text for Qwen2.5

Query->BeginQuery(TEXT("<|im_start|>user\nWhat do you sell?<|im_end|>\n<|im_start|>assistant\n"),
                  /*MaxNewTokens*/ 64, Config, Error);

// Then once per frame, for example from an actor's Tick:
bool bSucceeded = false;
FSuperSLMQueryReadout Readout;
if (Query->TickQuery(DeltaSeconds, bSucceeded, Readout, Error) && bSucceeded)
{
    ShowSpeechBubble(Readout.VoicedReply);
}
```

Heavier scenes can set `FrameBudgetLayers` to 4 to 12 layers per frame, to spend less GPU time per frame.

[Getting Started](docs/GETTING_STARTED.md) covers the full setup and the lower-level API
(sequences, schemas, adapters, save and restore).

## Models

**The example model.** Each release attaches one ready-to-use model: Qwen2.5-0.5B-Instruct,
converted with SuperSLM at a context length of 4096, with the example project's schemas. It is a
release download rather than a file in the repository, attached to each release on the
[Releases](https://github.com/dansupergameprogrammer/SuperSLM-Unreal/releases) page.

| | |
|---|---|
| File | `qwen2.5-0.5b-instruct-cap4096.sslm` |
| Size | 510,316,184 bytes |
| SHA-256 | `9ccf7e378bbe47aa0ffd3810aa82875926cbe51af1bdfa08393c3fae657463da` |
| License | Apache-2.0, from the source checkpoint: Qwen2.5-0.5B-Instruct by the Qwen team (Alibaba Cloud), converted and quantized by this project |

**Your own models.** No other converted models are distributed. Download a checkpoint under its own
license, convert it with SuperSLM's converter, and import the `.sslm`. The plugin is not tied to one
model. See [Assets and Import](docs/ASSETS_AND_IMPORT.md).

## How it relates to SuperSLM

SuperSLM is the engine-independent runtime: the `.sslm` format, the converter, the inference kernels,
constrained decoding and the determinism guarantee. This plugin builds SuperSLM's sources, vendored
unmodified at a pinned release tag (`v1.19.0` in release 1.5.2; the unreleased 1.6.0 pins the 1.20.0 candidate), with the engine's own toolchain. Nothing is
downloaded at build time and no prebuilt library is used. For the runtime's internals, see the
[SuperSLM repository](https://github.com/dansupergameprogrammer/SuperSLM).

## Performance today

Measured with 1.2 in a packaged Development build of the example on one machine (AMD Ryzen 9
3950X, NVIDIA RTX 2080 SUPER), with the 0.5B example model and the frame rate capped at 60, over
three runs. The query reads 123 prompt tokens (41 for the order, 82 for the reply, which includes
the order) and generates 35 (a 28-token JSON order, then a 7-token reply).

This table is 1.2's. 1.3, 1.4 and 1.5 have not been timed in this scene yet; what it changes is measured by
SuperSLM on the same CPU and model: schema-bound generation of the example order took 1,257 ms at
1.2's engine and 921 ms at 1.3's, with the same tokens, timed in one session; a later session
timed 1.3 at 897 ms with skip-ahead off and 604 ms with Exact (see
[Skip-ahead](docs/ARCHITECTURE.md#skip-ahead-for-schema-bound-generations)). A cached or cooked
prefix also removes its prompt reading from a query.

| | CPU backend | CPU backend, threaded generation (opt-in) | GPU, 4 layers per frame | GPU, 8 layers per frame | GPU, 12 layers per frame | GPU, whole token (24 layers) per frame |
|---|---|---|---|---|---|---|
| Potion-shop query (order plus reply), start to answer | about 4.1 s (238 to 256 frames) | about 3.6 s (217 to 218 frames) | about 15.8 s (946 to 949 frames) | about 8.0 s (481 frames) | about 5.4 s (326 frames) | about 2.8 s (171 frames) |
| Reading the 123 prompt tokens, to each first token | about 2.6 s, about 47 tokens per second | about 2.5 s, about 50 tokens per second | about 12.5 s, about 10 tokens per second | about 6.4 s, about 19 tokens per second | about 4.3 s, about 28 tokens per second | about 2.3 s, about 54 tokens per second |
| Generating the other 33 tokens | about 1.5 s, about 22 tokens per second | about 1.2 s, about 28 tokens per second | about 3.3 s, about 10 tokens per second | about 1.6 s, about 20 tokens per second | about 1.1 s, about 30 tokens per second | about 0.6 s, about 58 tokens per second |
| GPU time per frame, scene rendering | | | about 3.4 ms | about 3.9 ms | about 4.2 to 4.9 ms | about 6.6 ms |

The answers are the same tokens in every column, and the same as 1.0 gave. These rates are set by
the frame rate as much as by the hardware. The GPU backend runs one slice per frame, so at 60 frames
per second it handles at most 60 × layers per frame ÷ 24 tokens per second: 10, 20, 30 and 60 at
4, 8, 12 and 24 layers, which is what it reached in generation. The example project now runs a
whole token per frame by default (the last column): on this machine it answered in about 2.8 s,
171 frames in 2,834 ms, which is the 60 fps cap's rate on average. Per-frame times were not recorded
in these runs. The example's Thinking/Frame Budget control trades GPU time
per frame for that rate. On the CPU, prompts are read in chunks of 8 tokens (the two prompts took
about 6.2 s in 1.0, against 9.6 s for the whole query), and each generated token's job takes about
three frames. Threaded generation (`bParallelDecode` in the runtime config, or
`SuperSLM.SetDecodeMode 1 --save`) splits each generated token's work across four cores, which
made generation about a fifth faster here (about two frames per token) and left prompt reading as
it was. It is off by default because it also takes memory bandwidth from the rest of the game, so
measure it in your own scene before turning it on. The GPU times include the scene's own rendering while the slice ran, so they are an
upper bound on SuperSLM's share. The game thread's own cost stays small throughout: the CPU
backend's per-frame bookkeeping stays under 1 ms, which the example's test checks on every tick (at
most 0.07 ms in these runs). Every figure, with its conditions, is in
[What 1.0 covers](docs/STATUS.md#measured).

## Known limitations

- Windows x64 only for now. The GPU backend is Windows-only.
- GPU determinism is not claimed, and the self-check's GPU verdict is withheld.
- On the GPU, shared prompt prefixes need the shared page pool ([Paging](docs/PAGING.md)).
- The prefix cache and skip-ahead are set in C++, and on the GPU the cache needs the shared page pool: the
  Load node has no cache input, and no Blueprint request carries the skip-ahead setting. On the GPU,
  `Exact` skip-ahead runs on the one-call path only.
- The plugin uses greedy decoding; sampling is not exposed.
- Performance is still being tuned, and every published figure comes from one development machine.

The complete list, with every measured figure and the machine it came from, is in
[What 1.0 covers](docs/STATUS.md) and the [changelog](CHANGELOG.md).

## Also in this repository

- **`Plugins/SuperSLMUnrealMCP`**, an optional MCP toolset through which an AI agent can inspect a
  model and run schema-constrained inference into data tables from the editor. It is disabled by
  default, experimental, and needs the engine's experimental MCP plugins.
- **`ExampleProject`**, the potion shop.
- **`docs/`**, the documentation below.

## Documentation

| | |
|---|---|
| [Getting Started](docs/GETTING_STARTED.md) | Install, import a model, make a first request, run the example. |
| [Blueprint and C++ API](docs/BLUEPRINT_API.md) | Every node and call. |
| [Assets and Import](docs/ASSETS_AND_IMPORT.md) | Models, schemas, adapters and cooking. |
| [Architecture](docs/ARCHITECTURE.md) | How the two backends schedule work, where memory lives, the prefix cache and skip-ahead. |
| [Determinism](docs/DETERMINISM.md) | What is guaranteed, and the self-check. |
| [Profiling](docs/PROFILING.md) and [Tooling](docs/TOOLING.md) | Unreal Insights, editor tools, the cost estimate and the MCP toolset. |
| [What 1.0 covers](docs/STATUS.md) | Tested platforms, limits and measurements. |

## Contributing, security and license

See [CONTRIBUTING.md](CONTRIBUTING.md) for building and testing, and [SECURITY.md](SECURITY.md) to
report a vulnerability privately.

Apache License 2.0, the same as SuperSLM. See [LICENSE](LICENSE) and [NOTICE](NOTICE). The example
model is distributed under its source checkpoint's license, as above.

Unreal and Unreal Engine are trademarks or registered trademarks of Epic Games, Inc. in the United
States of America and elsewhere. This project is not affiliated with, endorsed by or sponsored by
Epic Games, Inc. or Alibaba Cloud.
