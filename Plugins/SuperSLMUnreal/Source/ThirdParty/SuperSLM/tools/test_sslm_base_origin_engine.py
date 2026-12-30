"""SuperSLM 1.20.0, the base origin record: the attach tool's own output on the engine.

The other suites grade the two halves apart: the C++ cells map derived files built by
tests/support/base_origin_fixture.h, and tools/test_sslm_attach_origin.py reads the tool's output with struct.
Here the file the engine loads is the one `sslm_attach_tokenizer.py` wrote:

- a complete synthetic model (the T-2199 S8 fixture at the vocabulary size of tests/fixtures/qwen2.5-1.5b.tok.sslm),
  that tokenizer attached to it with and without `--no-origin`, and a synthetic adapter converted against the
  model before the attach (tools/gen_multirow_adapter_fixture.py);
- `sslm_generate --adapter` loads the adapter on the attached file and generates, refuses it on the
  `--no-origin` file as a base-hash mismatch, and refuses a base whose record is malformed;
- cell AO9/E7 of `superslm_precache_e1` maps the same files through `sslm_model_map` and `sslm_adapter_map`.

The binaries are found through SSLM_GENERATE and SUPERSLM_PRECACHE_E1, else under build/ (and build/Release);
a cell whose binary is not built skips. SSLM_VERIFY, when it names a built verifier, is given to the attach tool.
"""
import os
import re
import struct
import subprocess
import sys
from dataclasses import replace
from pathlib import Path

import pytest

TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import sslm_format as F

TOKENIZER = ROOT / "tests" / "fixtures" / "qwen2.5-1.5b.tok.sslm"
VOCAB_SIZE = 151936  # at least the tokenizer's 151665 entries: the loader refuses a tokenizer larger than the model's
BASE_ORIGIN = 44
_BUILT = {}


def _binary(variable, name):
    candidates = [os.environ.get(variable)] + [str(ROOT / "build" / p) for p in (
        name, f"Release/{name}", f"{name}.exe", f"Release/{name}.exe")]
    found = next((c for c in candidates if c and Path(c).is_file()), None)
    if found is None:
        pytest.skip(f"{name} is not built (set {variable}, or cmake --build build --target {name})")
    return found


def _run(*args, env=None):
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=900, env=env)


@pytest.fixture(scope="module")
def generate():
    return _binary("SSLM_GENERATE", "sslm_generate")


@pytest.fixture(scope="module")
def precache_e1():
    return _binary("SUPERSLM_PRECACHE_E1", "superslm_precache_e1")


@pytest.fixture(scope="module")
def files(tmp_path_factory):
    """base.sslm, attached.sslm, attached-no-origin.sslm, adapter.sslm and malformed.sslm, in one directory."""
    if "dir" in _BUILT:
        return _BUILT["dir"]
    if not TOKENIZER.is_file():
        pytest.skip(f"the tokenizer artifact {TOKENIZER} is absent")
    sys.path.insert(0, str(TOOLS_DIR / "reference_pipeline"))
    import convert_model as CM
    import pipeline as PL
    import _t2199_s8_synthetic_full_model_fixture as S8
    out = tmp_path_factory.mktemp("origin-engine")
    model = PL.fixture_model(replace(S8.build_config(), vocab_size=VOCAB_SIZE))
    norm = (".q_norm.gain", ".k_norm.gain")
    model = replace(model, weights={k: v for k, v in model.weights.items() if not k.endswith(norm)},
                    weight_scales={k: v for k, v in model.weight_scales.items() if not k.endswith(norm)})
    sections, _ = CM.build_sections(model)
    base = out / "base.sslm"
    base.write_bytes(F.build_artifact(sections, flags=CM.artifact_flags_for_model(model))[0])

    verifier = os.environ.get("SSLM_VERIFY")
    check = ["--verifier", verifier] if verifier and Path(verifier).is_file() else []
    attach = [sys.executable, TOOLS_DIR / "sslm_attach_tokenizer.py", "--base", base, "--tokenizer", TOKENIZER]
    r = _run(*attach, "--out", out / "attached.sslm", *check)
    assert r.returncode == 0, r.stderr[-600:]
    r = _run(*attach, "--out", out / "attached-no-origin.sslm", "--no-origin", *check)
    assert r.returncode == 0, r.stderr[-600:]
    r = _run(sys.executable, TOOLS_DIR / "gen_multirow_adapter_fixture.py", base, out / "adapter.sslm")
    assert r.returncode == 0, r.stderr[-600:]

    # Construction: the tool's file differs from the base's hash and its record lists the base alone; the adapter
    # names the base.
    base_hash = F.read_header(str(base))["integrity_hash"]
    attached = F.read_header(str(out / "attached.sslm"))
    assert attached["integrity_hash"] != base_hash
    assert F.read_section_bytes(str(out / "attached.sslm"), BASE_ORIGIN) == b"ORG1" + struct.pack("<III", 1, 1, 0) + base_hash
    assert F.read_section_bytes(str(out / "attached-no-origin.sslm"), BASE_ORIGIN) is None
    assert F.read_section_bytes(str(out / "adapter.sslm"), F.SectionType.PROVENANCE)[16:48] == base_hash

    # The attached file with its record replaced by one that lists the base twice (written here, not by the tool).
    kept = [F.Section(s["type"], bytes(attached["data"][s["offset"]:s["offset"] + s["byte_size"]]), dtype=s["dtype"],
                      elem_count=s["elem_count"], alignment=s["alignment"])
            for s in attached["sections"] if s["type"] != BASE_ORIGIN]
    twice = b"ORG1" + struct.pack("<III", 1, 2, 0) + base_hash + base_hash
    (out / "malformed.sslm").write_bytes(
        F.build_artifact(kept + [F.Section(BASE_ORIGIN, twice, dtype=F.Dtype.RAW)], flags=attached["flags"])[0])
    _BUILT["dir"] = out
    return out


def _generate(binary, model, adapter=None):
    args = [binary, model, TOKENIZER, "hello", "--max-new", "4"] + (["--adapter", adapter] if adapter else [])
    return _run(*args)


def _tokens(result):
    found = re.search(r"^output_tokens \((\d+)\):(.*)$", result.stdout, flags=re.M)
    assert found, result.stdout[-400:] + result.stderr[-400:]
    tokens = [int(t) for t in found.group(2).split()]
    assert len(tokens) == int(found.group(1))
    return tokens


def test_sslm_generate_loads_the_adapter_on_the_attached_file(generate, files):
    binary = generate
    on_base = _generate(binary, files / "base.sslm", files / "adapter.sslm")
    assert on_base.returncode == 0 and "adapter loaded:" in on_base.stdout, on_base.stderr[-600:]
    on_attached = _generate(binary, files / "attached.sslm", files / "adapter.sslm")
    assert on_attached.returncode == 0, on_attached.stdout[-300:] + on_attached.stderr[-600:]
    assert "adapter loaded:" in on_attached.stdout, on_attached.stdout[-600:]
    assert len(_tokens(on_attached)) == 4 and _tokens(on_attached) == _tokens(on_base)


def test_sslm_generate_refuses_the_adapter_on_the_no_origin_file(generate, files):
    binary = generate
    control = _generate(binary, files / "attached-no-origin.sslm")
    assert control.returncode == 0 and len(_tokens(control)) == 4, control.stderr[-600:]
    refused = _generate(binary, files / "attached-no-origin.sslm", files / "adapter.sslm")
    assert refused.returncode == 1
    assert "stage=adapter_load" in refused.stderr and "BaseHashMismatch" in refused.stderr, refused.stderr[-600:]
    assert "adapter loaded:" not in refused.stdout and "output_tokens" not in refused.stdout


def test_sslm_generate_refuses_a_base_with_a_malformed_record(generate, files):
    binary = generate
    refused = _generate(binary, files / "malformed.sslm", files / "adapter.sslm")
    assert refused.returncode == 1
    assert "stage=adapter_load" in refused.stderr and "BaseOrigin" in refused.stderr, refused.stderr[-600:]
    assert "adapter loaded:" not in refused.stdout and "output_tokens" not in refused.stdout


def test_the_c_verbs_map_the_adapter_on_the_attached_file(precache_e1, files):
    """Cell AO9/E7: sslm_model_map of the three files, sslm_adapter_map of the adapter on each."""
    binary = precache_e1
    result = _run(binary, "=AO9/E7", env=dict(os.environ, SUPERSLM_BASE_ORIGIN_TOOL_DIR=str(files)))
    text = result.stdout + result.stderr
    assert result.returncode == 0, text[-1200:]
    ran = re.search(r"AO9/E7 green \((\d+) checks, 0 failed\)", text)
    assert ran and int(ran.group(1)) == 14, text[-1200:]  # the cell's whole count: a leg that did not run shows
