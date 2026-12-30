"""SuperSLM 1.20.0, the base origin record in `sslm_attach_schema.py`, and the two attach tools in a chain
(plan superslm-1p20-adapter-base-origin §2.2, test T4).

The schema tool writes a `BaseOrigin` section (type 44, 'ORG1') in its output: the base's own list if it carries
one, then the base's integrity hash. A model that had its tokenizer attached (`sslm_attach_tokenizer.py`) and then
its schemas therefore carries two hashes, oldest first. Every other section of the base is byte for byte the
base's. `--no-origin` writes none and drops an inherited one. A base whose list is 16 long is refused.

These cells use the attachment fixtures of test_cv2_attach.py (the pinned tokenizer, T3094_TOKENIZER_DIR) and the
independent verifier, which the schema tool always runs: SSLM_VERIFY, else the build/ paths test_cv2_attach.py
searches. Without either they skip, as that file's cells do. The ORG1 reader and writer are written here from the
plan's table; the container level of the tokenizer tool is tools/test_sslm_attach_origin.py.
"""
from __future__ import annotations

import hashlib
import os
import struct
import subprocess
import sys
from pathlib import Path

import pytest

import cv2_artifact as R
import cv2_attach_fixtures as AF
import cv2_fixtures as F

SCHEMA_TOOL = Path(os.environ.get("CV2_ATTACH_TOOL", F.TOOLS / "sslm_attach_schema.py"))
TOKENIZER_TOOL = Path(os.environ.get("SSLM_ATTACH_TOKENIZER_TOOL", F.TOOLS / "sslm_attach_tokenizer.py"))
BASE_ORIGIN = 44
CHAT_TEMPLATE = 21
_BUILT = {}


def org1(hashes, *, version=1, count=None, reserved=0):
    return b"ORG1" + struct.pack("<III", version, len(hashes) if count is None else count, reserved) + b"".join(hashes)


def parse_org1(data):
    assert len(data) >= 16 and data[:4] == b"ORG1"
    version, count, reserved = struct.unpack_from("<III", data, 4)
    assert version == 1 and reserved == 0 and 1 <= count <= 16 and len(data) == 16 + 32 * count
    hashes = [data[16 + 32 * i:48 + 32 * i] for i in range(count)]
    assert len(set(hashes)) == count
    return hashes


def stored_hash(path):
    data = Path(path).read_bytes()
    assert hashlib.sha256(data[:32] + bytes(32) + data[64:]).digest() == data[32:64], f"{path} is not sealed"
    return data[32:64]


def sections(path):
    return R.read_container(Path(path).read_bytes())["sections"]


def origin_of(path):
    found = [s for s in sections(path) if s["type"] == BASE_ORIGIN]
    assert len(found) <= 1, "more than one BaseOrigin section"
    return parse_org1(found[0]["data"]) if found else []


def without(path, *types):
    return [s for s in sections(path) if s["type"] not in types]


@pytest.fixture(scope="module")
def verifier():
    candidates = [os.environ.get("SSLM_VERIFY")] + [str(F.ROOT / "build" / p) for p in (
        "sslm_verify", "Release/sslm_verify", "sslm_verify.exe", "Release/sslm_verify.exe")]
    found = next((c for c in candidates if c and Path(c).is_file()), None)
    if found is None:
        pytest.skip("sslm_verify not built (set SSLM_VERIFY, or cmake --build build --target sslm_verify)")
    return found


@pytest.fixture(scope="module")
def fx(tmp_path_factory):
    if not (F.TOKENIZER_DIR / "tokenizer.json").is_file():
        pytest.skip(f"pinned tokenizer absent at {F.TOKENIZER_DIR} (set T3094_TOKENIZER_DIR)")
    if "fx" not in _BUILT:
        _BUILT["fx"] = AF.build(tmp_path_factory.mktemp("attach-origin"))
    return _BUILT["fx"]


def attach_schema(fx, verifier, base, out, *extra):
    args = [sys.executable, str(SCHEMA_TOOL), "--base", str(base), "--ckpt", str(fx["ckpt"]),
            "--schema", f"g1:{fx['g1']}", "--out", str(out), "--verifier", verifier, *extra]
    return subprocess.run(args, capture_output=True, text=True, timeout=1800)


def tokenizer_artifact(fx, tmp_path):
    """The tokenizer artifact the tokenizer tool takes: the base's TOKENIZER and UNICODE_TABLES sections and a
    CHAT_TEMPLATE section, as `convert_tokenizer` writes them."""
    SF, _ = AF._tools()
    secs, _ = AF._sections_of(SF, fx["base"])
    keep = [s for s in secs if s.type in AF.TOKENIZER_PAIR(SF)]
    keep.append(SF.Section(SF.SectionType.CHAT_TEMPLATE, b'{"chat_template": null}'))
    path = tmp_path / "tokenizer-only.sslm"
    path.write_bytes(SF.build_artifact(keep)[0])
    return path


def rewrite(fx, source, path, extra):
    """`source` with `extra` sections appended (flags kept), written at `path`."""
    SF, _ = AF._tools()
    secs, flags = AF._sections_of(SF, source)
    path.write_bytes(SF.build_artifact(secs + extra, flags=flags)[0])
    return path


def test_schema_attach_lists_the_base_and_copies_its_sections(fx, verifier, tmp_path):
    out = tmp_path / "out.sslm"
    result = attach_schema(fx, verifier, fx["base"], out)
    assert result.returncode == 0 and out.is_file(), result.stderr[-600:]
    base_hash = stored_hash(fx["base"])
    assert origin_of(out) == [base_hash]
    assert stored_hash(out) not in origin_of(out)
    assert without(out, BASE_ORIGIN, R.SCHEMA_MASKS) == sections(fx["base"])
    assert R.read_container(out.read_bytes())["flags"] == R.read_container(fx["base"].read_bytes())["flags"]
    # the record is written last, after the schema masks, behind the base's sections in their order
    assert [s["type"] for s in sections(out)] == [s["type"] for s in sections(fx["base"])] + [R.SCHEMA_MASKS, BASE_ORIGIN]


def test_tokenizer_then_schema_lists_both_oldest_first(fx, verifier, tmp_path):
    """The game's case: a model with no tokenizer (A), the tokenizer attached (B), then a schema (C). C lists A's
    hash, then B's, and an adapter converted against any of the three names a file C accepts."""
    a = fx["model_only"]
    b = tmp_path / "with-tokenizer.sslm"
    tok = subprocess.run([sys.executable, str(TOKENIZER_TOOL), "--base", str(a), "--tokenizer",
                          str(tokenizer_artifact(fx, tmp_path)), "--out", str(b), "--verifier", verifier],
                         capture_output=True, text=True, timeout=1800)
    assert tok.returncode == 0 and b.is_file(), tok.stderr[-600:]
    assert origin_of(b) == [stored_hash(a)]
    assert without(b, BASE_ORIGIN, R.TOKENIZER, R.UNICODE_TABLES, CHAT_TEMPLATE) == sections(a)
    c = tmp_path / "with-schema.sslm"
    result = attach_schema(fx, verifier, b, c)
    assert result.returncode == 0 and c.is_file(), result.stderr[-600:]
    assert origin_of(c) == [stored_hash(a), stored_hash(b)]
    # B's record is replaced, not kept in its place: C has one, and it is the last section
    assert [s["type"] for s in sections(c)] == [s["type"] for s in without(b, BASE_ORIGIN)] + [R.SCHEMA_MASKS, BASE_ORIGIN]
    assert len({stored_hash(a), stored_hash(b), stored_hash(c)}) == 3
    # every section of B but its record is in C byte for byte, in B's order; C adds the schema masks and its record
    assert without(c, BASE_ORIGIN, R.SCHEMA_MASKS) == without(b, BASE_ORIGIN)
    # the model's own sections are still A's
    assert without(c, BASE_ORIGIN, R.SCHEMA_MASKS, R.TOKENIZER, R.UNICODE_TABLES, CHAT_TEMPLATE) == sections(a)


def test_no_origin_writes_none_and_drops_an_inherited_one(fx, verifier, tmp_path):
    out = tmp_path / "plain.sslm"
    result = attach_schema(fx, verifier, fx["base"], out, "--no-origin")
    assert result.returncode == 0 and out.is_file(), result.stderr[-600:]
    assert origin_of(out) == []
    assert without(out, R.SCHEMA_MASKS) == sections(fx["base"])
    SF, _ = AF._tools()
    carrying = rewrite(fx, fx["base"], tmp_path / "carrying.sslm",
                       [SF.Section(BASE_ORIGIN, org1([hashlib.sha256(b"an ancestor").digest()]), dtype=SF.Dtype.RAW)])
    out2 = tmp_path / "dropped.sslm"
    result = attach_schema(fx, verifier, carrying, out2, "--no-origin")
    assert result.returncode == 0 and out2.is_file(), result.stderr[-600:]
    assert origin_of(out2) == []
    assert without(out2, R.SCHEMA_MASKS) == sections(fx["base"])
    # the same base without the flag inherits the list
    out3 = tmp_path / "inherited.sslm"
    result = attach_schema(fx, verifier, carrying, out3)
    assert result.returncode == 0, result.stderr[-600:]
    assert origin_of(out3) == [hashlib.sha256(b"an ancestor").digest(), stored_hash(carrying)]


def test_a_sixteen_long_list_is_refused(fx, verifier, tmp_path):
    SF, _ = AF._tools()
    hashes = [hashlib.sha256(b"ancestor %d" % i).digest() for i in range(16)]
    fifteen = rewrite(fx, fx["base"], tmp_path / "fifteen.sslm",
                      [SF.Section(BASE_ORIGIN, org1(hashes[:15]), dtype=SF.Dtype.RAW)])
    out = tmp_path / "sixteen-out.sslm"
    result = attach_schema(fx, verifier, fifteen, out)
    assert result.returncode == 0, result.stderr[-600:]
    assert origin_of(out) == hashes[:15] + [stored_hash(fifteen)]
    full = rewrite(fx, fx["base"], tmp_path / "sixteen.sslm", [SF.Section(BASE_ORIGIN, org1(hashes), dtype=SF.Dtype.RAW)])
    refused = tmp_path / "refused.sslm"
    result = attach_schema(fx, verifier, full, refused)
    assert result.returncode != 0 and not refused.exists()
    assert "16" in result.stderr and "origin" in result.stderr.lower() and "--no-origin" in result.stderr, result.stderr


def test_a_malformed_inherited_record_is_refused(fx, verifier, tmp_path):
    SF, _ = AF._tools()
    h = hashlib.sha256(b"an ancestor").digest()
    bad = rewrite(fx, fx["base"], tmp_path / "repeated.sslm", [SF.Section(BASE_ORIGIN, org1([h, h]), dtype=SF.Dtype.RAW)])
    out = tmp_path / "out.sslm"
    result = attach_schema(fx, verifier, bad, out)
    assert result.returncode != 0 and not out.exists()
    # The tool's own refusal, made before the verifier sees the base (which refuses this record too).
    assert "base origin record cannot be written" in result.stderr and "twice" in result.stderr, result.stderr
    # With --no-origin the tool does not read the record; the base is still refused, by the verifier, because no
    # engine loads it. (For the tokenizer tool, which runs no verifier on its base, --no-origin is a way out:
    # tools/test_sslm_attach_origin.py.)
    result = attach_schema(fx, verifier, bad, out, "--no-origin")
    assert result.returncode != 0 and not out.exists()
    assert "cannot be written" not in result.stderr and "rejected by the independent artifact verifier" in result.stderr, \
        result.stderr
    assert "BaseOriginRejected" in result.stderr, result.stderr
    # Records wrong in a higher byte of a header word alone, version 0, whole extra hashes, and a repeat the first
    # entry takes no part in.
    g = hashlib.sha256(b"another ancestor").digest()
    for name, payload in [("version 0", org1([h], version=0)),
                          ("count 1 over two hashes", org1([h, g], count=1)),
                          ("version 0x101", org1([h], version=0x101)),
                          ("count 0x10001 over one hash", org1([h], count=0x10001)),
                          ("reserved 0x01000000", org1([h], reserved=0x01000000)),
                          ("a repeated hash, second and third of three", org1([h, g, g]))]:
        other = rewrite(fx, fx["base"], tmp_path / "other.sslm", [SF.Section(BASE_ORIGIN, payload, dtype=SF.Dtype.RAW)])
        result = attach_schema(fx, verifier, other, out)
        assert result.returncode != 0 and not out.exists(), name
        assert "base origin record cannot be written" in result.stderr, f"{name}: {result.stderr}"


def _old_verifier(tmp_path, accepts=None):
    """A stand-in for an sslm_verify built before 1.20.0: it refuses a file the way that loader refuses the
    record's section type. `accepts`: a file name it passes instead, so that the refusal falls on the tool's
    output and not on its base."""
    refusal = "REJECTED: UnknownSection -- unknown section type 44"
    if os.name == "nt":
        path = tmp_path / "old_verify.cmd"
        passes = f'if /i "%~nx1"=="{accepts}" exit /b 0\r\n' if accepts else ""
        path.write_text(f"@echo off\r\n{passes}echo {refusal} 1>&2\r\nexit /b 1\r\n")
    else:
        path = tmp_path / "old_verify.sh"
        passes = f'[ "$(basename "$1")" = "{accepts}" ] && exit 0\n' if accepts else ""
        path.write_text(f"#!/bin/sh\n{passes}echo '{refusal}' 1>&2\nexit 1\n")
        path.chmod(0o755)
    return str(path)


def test_a_verifier_from_before_1_20_is_named_in_both_refusals(fx, tmp_path):
    """The schema tool runs the verifier twice. An old one that refuses the output is named, with both ways out
    (rebuild it, or --no-origin). An old one that refuses a base which already carries a record is named too, and
    there the advice is to rebuild alone: leaving the record out of the output does not make the base verify."""
    out = tmp_path / "out.sslm"
    result = attach_schema(fx, _old_verifier(tmp_path, accepts=fx["base"].name), fx["base"], out)
    assert result.returncode != 0 and not out.exists()
    assert "verifier rejected the attached artifact" in result.stderr, result.stderr
    assert "before 1.20.0" in result.stderr and "rebuild" in result.stderr and "--no-origin" in result.stderr, result.stderr

    SF, _ = AF._tools()
    carrying = rewrite(fx, fx["base"], tmp_path / "carrying.sslm",
                       [SF.Section(BASE_ORIGIN, org1([hashlib.sha256(b"an ancestor").digest()]), dtype=SF.Dtype.RAW)])
    result = attach_schema(fx, _old_verifier(tmp_path), carrying, out)
    assert result.returncode != 0 and not out.exists()
    assert "before any schema is attached" in result.stderr, result.stderr
    assert "before 1.20.0" in result.stderr and "rebuild" in result.stderr, result.stderr
    assert "--no-origin" not in result.stderr, result.stderr
