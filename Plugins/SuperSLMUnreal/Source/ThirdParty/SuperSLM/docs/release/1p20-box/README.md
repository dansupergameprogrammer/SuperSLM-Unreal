# 1.20.0 box sitting: run sheet

Plan superslm-prefix-delta-1p18 §8 S3. One sitting of about 20 minutes, Dan nearby (home box: short runs only).
Run it on the merged release tree, after 1.16.0 through 1.19.0 have landed; the status ordinal may have moved then.

**P0. Worktree.** `git -C D:\SuperSLM worktree add D:\_scratch\delta-1p20\src <release-tree commit>` (scratch under
`D:\_scratch\delta-1p20`, per the disk rules). Never on `develop`/`main` directly.

**P1. Run.** `powershell -ExecutionPolicy Bypass -File D:\_scratch\delta-1p20\src\docs\release\1p20-box\run-1p20-box.ps1`

Steps, each resumable (`out\<step>.done`):

| Step | What | Pass |
|---|---|---|
| verbs | the committed `c_abi_verbs.txt` against the headers | equal, both 1.20.0 verbs present, `sslm_seq_jump_forward` at line 48 |
| build-msvc | MSVC 14.34 Release: engine, precache E1 and unpinned targets, `superslm_tests` | builds |
| e6-msvc | every E6 cell + `check_spd1.py --self-test` on D15's blobs | all green |
| x2 | export check against the committed lists | green |
| e1-msvc | the whole precache E1 target (E2, E3, E6, D12) under `e4_box_env.ps1`, or the session's `SUPERSLM_PRECACHE_*` inputs when that file is absent | green |
| build-clangcl, e6-clangcl | the same build and E6 under clang-cl | green |
| gd | the GPU twin (plan §13) and the base origin record on the GPU: targets `gd` and `ao` of `tests\paged-kv-gpu\build_paged_kv_gpu.bat` built under MSVC 14.34 (the step prints the toolset and the compiler banner and stops on any other), then `pcg_cell_delta.exe`, `pcg_cell_delta_faults.exe` and `pcg_cell_base_origin.exe` with `--fixture-dir=<Scratch>\pkv-fixtures` | all three built (LINKED) and all three green |

**The gd step's adapter.** The kit has no adapter list. With no argument the cells run on the engine's default
adapter (the first hardware adapter by high-performance preference). `-AdapterIndex N` sets
`SSLM_GPU_ADAPTER_INDEX=N` for the step and names its done file and logs `gd-aN.*`, so the sitting on each adapter
(S8: RX 7900 XT, RTX 5060, RTX 2080 SUPER) is its own run in one scratch folder:
`... run-1p20-box.ps1 -Steps gd -AdapterIndex 1`. The step needs the build-msvc step's shaders
(`<Scratch>\build-msvc\shaders`), and each cell's log ends with its `checks=... -> PASS` line, which the step
copies to `status.txt`. Each cell's log starts with an `ADAPTER ...` line naming the adapter it ran on
(description, vendor id, device id); it is printed only, and no check reads it. A cell that has not finished in
300 s is killed and the step is red (the cells take about 10 s, 2 s and 5 s on the RX 7900 XT; the limit leaves
room for a first run on a cold driver), and a cell that exits 0 without its PASS line is red too. `tests\precache-gpu\apply_gpu_mutant.py` holds the planted bugs the two delta cells kill
(the `delta-*` mutants); they are not part of the sitting.

A scratch folder that already holds `gd.done` (or `gd-aN.done`) from an earlier kit skips the gd step, so
`pcg_cell_base_origin` never runs there: delete that done file to run the step with the new cell. In the e1-msvc
step's whole-target run, cell AO9/E7 prints `green (0 checks)` by design: it checks nothing without
`SUPERSLM_BASE_ORIGIN_TOOL_DIR`, and its 14 checks run in the manual step below.

**P1b. Manual run: the attach tool's output on the engine.** The kit runs no pytest, so run this by hand after
build-msvc, from the worktree root. It is the only run of `sslm_attach_tokenizer.py`'s own output through
`sslm_generate --adapter` and through `sslm_model_map` / `sslm_adapter_map` (cell AO9/E7) on the box; the cloud's
converter job runs the three `sslm_generate` cells and skips AO9/E7.

    cmake --build <Scratch>\build-msvc --target sslm_generate sslm_verify
    $env:SSLM_GENERATE = '<Scratch>\build-msvc\sslm_generate.exe'
    $env:SUPERSLM_PRECACHE_E1 = '<Scratch>\build-msvc\superslm_precache_e1.exe'
    $env:SSLM_VERIFY = '<Scratch>\build-msvc\sslm_verify.exe'
    python -m pytest tools\test_sslm_base_origin_engine.py -v -rs

The build-msvc step builds `superslm_precache_e1` and neither of the other two, hence the first line (in the
step's MSVC 14.34 environment). `SSLM_GENERATE` and `SUPERSLM_PRECACHE_E1` name the built binaries (without them
the test looks under `build\` and `build\Release\` of the worktree, and a cell whose binary is absent skips);
`SSLM_VERIFY` is optional and, when set, is given to the attach tool as its verifier. Pass: 4 passed, 0 skipped. A skip is not a pass. The test sets
`SUPERSLM_BASE_ORIGIN_TOOL_DIR` itself and requires AO9/E7 to report exactly 14 checks.

**P2. Commit (box session, on the release branch, `[skip ci]`):** the `out\status.txt` and logs under
`docs\release\1p20-box\results\`. The verb list, `build.bat`'s verb count (57) and cell 9.X2's line (48) were
committed when the delta branch was merged onto 1.19.1.

D12 (the schema-bound delta cell) is not written yet: it needs the synthetic schema fixtures, so it is written with
the box session's fixtures before this sitting, or the e1-msvc step runs without it and the record says so.
