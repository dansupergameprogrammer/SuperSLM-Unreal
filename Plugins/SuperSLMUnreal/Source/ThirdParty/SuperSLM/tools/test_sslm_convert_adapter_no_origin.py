"""SuperSLM 1.20.0, the base origin record and the adapter converter (plan superslm-1p20-adapter-base-origin
§2.2, test T8).

Only the two attach tools write a `BaseOrigin` section (type 44). The adapter converter writes none:

- `--fallback=merge` builds a whole model from a merged checkpoint. Its weights are not the base's, so its output
  must not claim the base (or anything) as an ancestor.
- the runtime-additive adapter artifact converted against a base that carries a record has no record of its own,
  and its ADP1 `base_artifact_hash` is that base file's own integrity hash, not one of the base's ancestors.
"""
import struct
import subprocess
import sys
from pathlib import Path

import pytest

_TOOLS_DIR = Path(__file__).resolve().parent
if str(_TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(_TOOLS_DIR))

from _calibrate_checkpoint_fixture import build_fixture_checkpoint  # noqa: E402
from _t2194_bf16_lora_fixture import build_bf16_lora_fixture  # noqa: E402
import test_1p19_adapter_merge_tied_lm_head as merge_fixture  # noqa: E402

import sslm_convert_adapter as A  # noqa: E402
import sslm_format as F  # noqa: E402

BASE_ORIGIN = 44


def _types(path):
    return [s["type"] for s in F.read_header(str(path))["sections"]]


def _run(cmd):
    return subprocess.run(cmd, cwd=str(_TOOLS_DIR), capture_output=True, text=True)


def test_the_merge_fallback_output_carries_no_record(tmp_path):
    base = merge_fixture._tied_base(tmp_path / "base")
    adapter = merge_fixture._adapter_for(tmp_path, base, "adapter")
    out = tmp_path / "merged.sslm"
    A.run_merge_quantize_conversion(adapter, out, skip_verify=True, verbose=False)
    types = _types(out)
    assert F.SectionType.WEIGHTS in types, "construction: the merge wrote no model"
    assert BASE_ORIGIN not in types


def test_an_adapter_converted_against_a_base_with_a_record_names_that_base_and_carries_none(tmp_path):
    checkpoint_dir = build_fixture_checkpoint(tmp_path / "checkpoint")
    calib_dir = tmp_path / "calib"
    r = _run([sys.executable, "calibrate_checkpoint.py", "--checkpoint", str(checkpoint_dir), "--out", str(calib_dir)])
    assert r.returncode == 0, f"calibrate_checkpoint.py failed:\n{r.stdout}\n{r.stderr}"
    plain = tmp_path / "base.sslm"
    r = _run([sys.executable, "convert_model.py", "--artifact", str(calib_dir), "--out", str(plain), "--skip-verify"])
    assert r.returncode == 0, f"convert_model.py failed:\n{r.stdout}\n{r.stderr}"
    assert BASE_ORIGIN not in _types(plain), "the model converter wrote a record"

    # The same model with a record listing `plain` (written here, as an attach tool's output would carry it).
    header = F.read_header(str(plain))
    sections = [F.Section(s["type"], bytes(header["data"][s["offset"]:s["offset"] + s["byte_size"]]), dtype=s["dtype"],
                          elem_count=s["elem_count"], alignment=s["alignment"]) for s in header["sections"]]
    record = b"ORG1" + struct.pack("<III", 1, 1, 0) + header["integrity_hash"]
    derived = tmp_path / "derived.sslm"
    derived.write_bytes(F.build_artifact(sections + [F.Section(BASE_ORIGIN, record, dtype=F.Dtype.RAW)],
                                         flags=header["flags"])[0])

    adapter_dir = build_bf16_lora_fixture(tmp_path / "adapter", base_model_name_or_path=str(checkpoint_dir), seed=0)
    out = tmp_path / "adapter.sslm"
    r = _run([sys.executable, "sslm_convert_adapter.py", "--adapter", str(adapter_dir), "--base", str(derived),
              "--out", str(out), "--skip-verify"])
    assert r.returncode == 0 and out.is_file(), f"sslm_convert_adapter.py failed:\n{r.stdout}\n{r.stderr}"
    assert BASE_ORIGIN not in _types(out)
    adp1 = F.read_section_bytes(str(out), F.SectionType.PROVENANCE)
    assert adp1[:4] == b"ADP1"
    assert adp1[16:48] == F.raw_integrity_hash(str(derived))
    assert adp1[16:48] != header["integrity_hash"]
