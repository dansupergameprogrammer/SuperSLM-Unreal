"""SuperSLM 1.20.0, the base origin record in the attach tools (plan superslm-1p20-adapter-base-origin §2.2,
test T4), on the container level.

`sslm_attach_tokenizer.py` (and `sslm_attach_schema.py`, whose cells with a real checkpoint are
tests/t3094-multicommand-s0/converter-v2/test_cv2_attach_origin.py) write a `BaseOrigin` section (type 44,
'ORG1') in their output: the base's own list if it carries one, then the base's integrity hash. Every other
section of the base is copied byte for byte. `--no-origin` writes none and drops an inherited one. A base whose
list is already 16 long is refused.

The tokenizer tool only moves sections, so these cells run it on small synthetic containers (it is given no
verifier). The ORG1 reader and writer below are written here from the plan's table, not imported from the tools.

The last cells run a built `sslm_verify` (SSLM_VERIFY, else build/sslm_verify and the other build/ paths
test_cv2_attach_origin.py searches; without one they skip) on records this file writes itself, well-formed and
malformed: the verifier parses the record as `sslm_model_map` does. The tool's own output on the engine is
tools/test_sslm_base_origin_engine.py. The two fixture builders that copy a base's sections
(t2199_b0_prepare_artifact.py, t2132_build_g5_fixture.py) extend the record the same way and are graded here,
with their refusal of a base whose stored integrity hash does not name its bytes.
"""
import hashlib
import json
import os
import struct
import subprocess
import sys
from pathlib import Path

import pytest

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import sslm_format as F

TOOL = Path(os.environ.get("SSLM_ATTACH_TOKENIZER_TOOL", TOOLS_DIR / "sslm_attach_tokenizer.py"))
BASE_ORIGIN = 44
TOKENIZER, CHAT_TEMPLATE, UNICODE_TABLES = 20, 21, 22


# ---- the record, written here from the plan's §2.1 table ----------------------------------------------------

def org1(hashes, *, magic=b"ORG1", version=1, count=None, reserved=0):
    return magic + struct.pack("<III", version, len(hashes) if count is None else count, reserved) + b"".join(hashes)


def parse_org1(data):
    assert len(data) >= 16 and data[:4] == b"ORG1", data[:16]
    version, count, reserved = struct.unpack_from("<III", data, 4)
    assert version == 1 and reserved == 0 and 1 <= count <= 16
    assert len(data) == 16 + 32 * count
    hashes = [data[16 + 32 * i:48 + 32 * i] for i in range(count)]
    assert len(set(hashes)) == count
    return hashes


def fake_hash(i):
    return hashlib.sha256(b"not an artifact %d" % i).digest()


# ---- containers -----------------------------------------------------------------------------------------------

def read(path):
    """[(type, dtype, elem_count, alignment, bytes)] in table order, the flags and the stored hash, read with
    struct alone; the stored hash is checked against the bytes."""
    data = Path(path).read_bytes()
    assert data[:4] == b"SSLM"
    count, flags = struct.unpack_from("<II", data, 12)
    stored = data[32:64]
    assert hashlib.sha256(data[:32] + bytes(32) + data[64:]).digest() == stored, "the output is not sealed"
    sections = []
    for i in range(count):
        row = 64 + 40 * i
        s_type, s_dtype, off, size, elems, align = struct.unpack_from("<IIQQQI", data, row)
        sections.append((s_type, s_dtype, elems, align, data[off:off + size]))
    return sections, flags, stored


def origin_of(path):
    """The output's record as a list of hashes ([] when it has no BaseOrigin section)."""
    found = [s for s in read(path)[0] if s[0] == BASE_ORIGIN]
    assert len(found) <= 1, "more than one BaseOrigin section"
    if not found:
        return []
    assert found[0][1] == F.Dtype.RAW and found[0][2] == len(found[0][4])
    return parse_org1(found[0][4])


def base_sections(extra=()):
    """A stand-in model: sections of several dtypes and alignments, so byte-for-byte copying has something to get
    wrong. The payloads are not a model's (the tokenizer tool does not read them)."""
    return [
        F.Section(F.SectionType.CONFIG, b"CFG1" + bytes(range(60))),
        F.Section(F.SectionType.WEIGHTS, bytes((i * 7) % 251 for i in range(1000)), alignment=4096),
        F.Section(F.SectionType.SIGMOID_LUT, struct.pack("<8i", *range(8))),
        F.Section(F.SectionType.BIASES, struct.pack("<3q", -1, 2, 1 << 40), alignment=8),
        F.Section(F.SectionType.PROVENANCE, b"provenance \x00\xff bytes"),
    ] + list(extra)


def write(path, sections, flags=0):
    path.write_bytes(F.build_artifact(sections, flags=flags)[0])
    return path


@pytest.fixture
def tok(tmp_path):
    return write(tmp_path / "tok.sslm", [
        F.Section(F.SectionType.CONFIG, b"the tokenizer artifact's own config"),
        F.Section(F.SectionType.TOKENIZER, b"TOK1 tables"),
        F.Section(F.SectionType.CHAT_TEMPLATE, b'{"chat_template": null}'),
        F.Section(F.SectionType.UNICODE_TABLES, b"UNI1 tables"),
    ])


def run(base, tok, out, *extra):
    return subprocess.run([sys.executable, str(TOOL), "--base", str(base), "--tokenizer", str(tok), "--out", str(out),
                           *extra], capture_output=True, text=True, timeout=600)


def attached(base, tok, out, *extra):
    result = run(base, tok, out, *extra)
    assert result.returncode == 0 and out.is_file(), result.stderr[-600:]
    return out


def others(path):
    """The sections that are neither the record nor the tokenizer's three."""
    return [s for s in read(path)[0] if s[0] not in (BASE_ORIGIN, TOKENIZER, CHAT_TEMPLATE, UNICODE_TABLES)]


# ---- T4 -----------------------------------------------------------------------------------------------------

def test_the_output_lists_the_base(tmp_path, tok):
    base = write(tmp_path / "base.sslm", base_sections(), flags=F.OPTION_G_FUSED_K_LANDING_FLAG)
    out = attached(base, tok, tmp_path / "out.sslm")
    _, base_flags, base_hash = read(base)
    sections, flags, out_hash = read(out)
    assert origin_of(out) == [base_hash]
    assert out_hash != base_hash and out_hash not in origin_of(out)
    assert flags == base_flags
    # every section of the base, in its order, byte for byte (type, dtype, element count, alignment, payload)
    assert others(out) == read(base)[0]
    assert [s[0] for s in sections].count(BASE_ORIGIN) == 1


def test_a_chain_appends_and_keeps_the_order(tmp_path, tok):
    """A base that already carries a record: the output's is that list, then the base's own hash, in one section."""
    h1, h2 = fake_hash(1), fake_hash(2)
    base = write(tmp_path / "base.sslm", base_sections([F.Section(BASE_ORIGIN, org1([h1, h2]), dtype=F.Dtype.RAW)]))
    out = attached(base, tok, tmp_path / "out.sslm")
    base_hash = read(base)[2]
    assert origin_of(out) == [h1, h2, base_hash]
    assert others(out) == [s for s in read(base)[0] if s[0] != BASE_ORIGIN]


def test_two_real_attaches_in_a_row(tmp_path, tok):
    """The tool's own output as the next base (its tokenizer sections taken out again, as a re-derivation would
    start from): one hash, then two, oldest first."""
    a = write(tmp_path / "a.sslm", base_sections())
    b = attached(a, tok, tmp_path / "b.sslm")
    # b carries the tokenizer already, so the tool refuses it as a base; rebuild b without those three sections
    # but with its record, which is what the next tool in a chain is handed.
    carried = [F.Section(t, d, dtype=dt, elem_count=n, alignment=al) for (t, dt, n, al, d) in read(b)[0]
               if t not in (TOKENIZER, CHAT_TEMPLATE, UNICODE_TABLES)]
    b2 = write(tmp_path / "b2.sslm", carried)
    c = attached(b2, tok, tmp_path / "c.sslm")
    assert origin_of(b) == [read(a)[2]]
    assert origin_of(c) == [read(a)[2], read(b2)[2]]


def test_no_origin_writes_none_and_drops_an_inherited_one(tmp_path, tok):
    plain = write(tmp_path / "plain.sslm", base_sections())
    out = attached(plain, tok, tmp_path / "out.sslm", "--no-origin")
    assert origin_of(out) == [] and others(out) == read(plain)[0]
    carrying = write(tmp_path / "carrying.sslm",
                     base_sections([F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW)]))
    out2 = attached(carrying, tok, tmp_path / "out2.sslm", "--no-origin")
    assert origin_of(out2) == []
    assert others(out2) == [s for s in read(carrying)[0] if s[0] != BASE_ORIGIN]
    # --no-origin on the same plain base gives the bytes the tool wrote before 1.20.0: the base's sections, then
    # the tokenizer's three, and nothing else.
    assert [s[0] for s in read(out)[0]] == [s[0] for s in read(plain)[0]] + [TOKENIZER, UNICODE_TABLES, CHAT_TEMPLATE]


def test_a_sixteen_long_list_is_refused_and_fifteen_is_not(tmp_path, tok):
    fifteen = [fake_hash(i) for i in range(15)]
    ok_base = write(tmp_path / "fifteen.sslm", base_sections([F.Section(BASE_ORIGIN, org1(fifteen), dtype=F.Dtype.RAW)]))
    out = attached(ok_base, tok, tmp_path / "out.sslm")
    assert origin_of(out) == fifteen + [read(ok_base)[2]]

    sixteen = fifteen + [fake_hash(15)]
    full = write(tmp_path / "sixteen.sslm", base_sections([F.Section(BASE_ORIGIN, org1(sixteen), dtype=F.Dtype.RAW)]))
    refused_out = tmp_path / "refused.sslm"
    result = run(full, tok, refused_out)
    assert result.returncode != 0 and not refused_out.exists()
    assert "16" in result.stderr and "origin" in result.stderr.lower(), result.stderr
    # --no-origin is the way out the refusal names, and it works on the same base.
    assert "--no-origin" in result.stderr
    assert origin_of(attached(full, tok, tmp_path / "dropped.sslm", "--no-origin")) == []


@pytest.mark.parametrize("name,payload", [
    ("magic", org1([fake_hash(1)], magic=b"ORG2")),
    ("version", org1([fake_hash(1)], version=2)),
    ("count 0", org1([], count=0)),
    ("count 17", org1([fake_hash(i) for i in range(17)])),
    ("reserved", org1([fake_hash(1)], reserved=1)),
    ("short by one", org1([fake_hash(1)])[:-1]),
    ("long by one", org1([fake_hash(1)]) + b"\x00"),
    ("count over the bytes", org1([fake_hash(1)], count=2)),
    ("a repeated hash", org1([fake_hash(1), fake_hash(2), fake_hash(1)])),
    ("empty", b""),
    # Each header word wrong in a higher byte alone, and wrong downwards; whole extra hashes; repeats the first
    # entry takes no part in.
    ("version 0", org1([fake_hash(1)], version=0)),
    ("version 0x101", org1([fake_hash(1)], version=0x101)),
    ("version 0x01000001", org1([fake_hash(1)], version=0x01000001)),
    ("count 0x101 over one hash", org1([fake_hash(1)], count=0x101)),
    ("count 0x10001 over one hash", org1([fake_hash(1)], count=0x10001)),
    ("count 0x01000001 over one hash", org1([fake_hash(1)], count=0x01000001)),
    ("count 1 over two hashes", org1([fake_hash(1), fake_hash(2)], count=1)),
    ("reserved 0x100", org1([fake_hash(1)], reserved=0x100)),
    ("reserved 0x01000000", org1([fake_hash(1)], reserved=0x01000000)),
    ("a repeated hash, second and third of three", org1([fake_hash(1), fake_hash(2), fake_hash(2)])),
    ("a repeated hash, the last two of sixteen", org1([fake_hash(i) for i in range(15)] + [fake_hash(14)])),
], ids=lambda v: v.replace(" ", "-") if isinstance(v, str) else "")
def test_a_malformed_inherited_record_is_refused(tmp_path, tok, name, payload):
    """The tool does not extend a record it cannot read: the output would claim ancestors nobody wrote."""
    base = write(tmp_path / "base.sslm", base_sections([F.Section(BASE_ORIGIN, payload, dtype=F.Dtype.RAW)]))
    out = tmp_path / "out.sslm"
    result = run(base, tok, out)
    assert result.returncode != 0 and not out.exists(), name
    assert "base origin record cannot be written" in result.stderr, result.stderr


def test_two_inherited_records_are_refused(tmp_path, tok):
    base = write(tmp_path / "base.sslm", base_sections([
        F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW),
        F.Section(BASE_ORIGIN, org1([fake_hash(2)]), dtype=F.Dtype.RAW)]))
    out = tmp_path / "out.sslm"
    result = run(base, tok, out)
    assert result.returncode != 0 and not out.exists()
    assert "base origin record cannot be written" in result.stderr, result.stderr


def test_the_record_is_the_last_section(tmp_path, tok):
    """Both tools' documents say the record is written last, and that an inherited one moves to the end."""
    base = write(tmp_path / "plain.sslm", base_sections())
    out = attached(base, tok, tmp_path / "out.sslm")
    assert [s[0] for s in read(out)[0]] == [s[0] for s in read(base)[0]] + [
        TOKENIZER, UNICODE_TABLES, CHAT_TEMPLATE, BASE_ORIGIN]
    first = write(tmp_path / "record-first.sslm",
                  [F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW)] + base_sections())
    out2 = attached(first, tok, tmp_path / "out2.sslm")
    types = [s[0] for s in read(out2)[0]]
    assert types[-1] == BASE_ORIGIN and types.count(BASE_ORIGIN) == 1
    assert origin_of(out2) == [fake_hash(1), read(first)[2]]


def test_no_origin_does_not_read_the_inherited_record(tmp_path, tok):
    """--no-origin drops an inherited record without reading it, so a malformed one does not block the way out."""
    base = write(tmp_path / "base.sslm",
                 base_sections([F.Section(BASE_ORIGIN, org1([fake_hash(1)], magic=b"ORG2"), dtype=F.Dtype.RAW)]))
    control = tmp_path / "refused.sslm"
    assert run(base, tok, control).returncode != 0 and not control.exists()
    out = attached(base, tok, tmp_path / "out.sslm", "--no-origin")
    assert origin_of(out) == []
    assert others(out) == [s for s in read(base)[0] if s[0] != BASE_ORIGIN]


def _with_origin_descriptor(tmp_path, name, *, dtype=None, reserved=None, elem_count=None):
    """A base whose BaseOrigin section has a well-formed ORG1 payload under a descriptor with one field the format
    forbids, re-sealed (the 40-byte descriptor: type, dtype, offset, size, element count, alignment, reserved)."""
    path = write(tmp_path / name, base_sections([F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW)]))
    data = bytearray(path.read_bytes())
    count, = struct.unpack_from("<I", data, 12)
    row = next(64 + 40 * i for i in range(count) if struct.unpack_from("<I", data, 64 + 40 * i)[0] == BASE_ORIGIN)
    if dtype is not None:
        struct.pack_into("<I", data, row + 4, dtype)
    if elem_count is not None:
        struct.pack_into("<Q", data, row + 24, elem_count)
    if reserved is not None:
        struct.pack_into("<I", data, row + 36, reserved)
    data[32:64] = bytes(32)
    data[32:64] = hashlib.sha256(data).digest()
    path.write_bytes(data)
    return path


@pytest.mark.parametrize("name,fault", [
    ("dtype Int8", {"dtype": F.Dtype.INT8}),
    ("descriptor reserved 1", {"reserved": 1}),
    ("element count 7 for 48 bytes", {"elem_count": 7}),
], ids=lambda v: v.replace(" ", "-") if isinstance(v, str) else "")
def test_a_base_origin_section_under_a_forbidden_descriptor_is_refused(tmp_path, tok, name, fault):
    """The tool reads the BaseOrigin section to extend it, so it holds that one descriptor to the container's
    rules (dtype Raw, reserved word zero, element count equal to the byte size) and does not extend a record
    stored under a descriptor the format forbids. The rule covers this descriptor alone: the tool does not check
    the reserved word of any other descriptor or of the header, and writes those as zero in its output."""
    base = _with_origin_descriptor(tmp_path, "base.sslm", **fault)
    out = tmp_path / "out.sslm"
    result = run(base, tok, out)
    assert result.returncode != 0 and not out.exists(), name
    assert "base origin record cannot be written" in result.stderr, result.stderr
    # The same descriptor untouched is the control, and --no-origin (which drops the section unread) the way out.
    assert origin_of(attached(_with_origin_descriptor(tmp_path, "control.sslm"), tok, tmp_path / "control-out.sslm")) != []
    assert origin_of(attached(base, tok, tmp_path / "dropped.sslm", "--no-origin")) == []


def _old_verifier(tmp_path):
    """A stand-in for an sslm_verify built before 1.20.0: it refuses every file the way that loader refuses the
    record's section type."""
    if os.name == "nt":
        path = tmp_path / "old_verify.cmd"
        path.write_text("@echo off\r\necho REJECTED: UnknownSection -- unknown section type 44 1>&2\r\nexit /b 1\r\n")
    else:
        path = tmp_path / "old_verify.sh"
        path.write_text("#!/bin/sh\necho 'REJECTED: UnknownSection -- unknown section type 44' 1>&2\nexit 1\n")
        path.chmod(0o755)
    return path


def test_a_verifier_from_before_1_20_is_named_in_the_refusal(tmp_path, tok):
    """The output is not kept when the verifier refuses it, and the refusal says why an old verifier does and
    what to do; a refusal for any other reason does not carry that advice."""
    base = write(tmp_path / "base.sslm", base_sections())
    out = tmp_path / "out.sslm"
    result = run(base, tok, out, "--verifier", _old_verifier(tmp_path))
    assert result.returncode != 0 and not out.exists()
    assert "before 1.20.0" in result.stderr and "--no-origin" in result.stderr, result.stderr
    assert F.old_verifier_hint("REJECTED: BadSigmoidLutContent -- node 3") == ""
    assert F.old_verifier_hint("REJECTED: UnknownSection -- unknown section type 45") == ""
    # When the file refused is the tool's input, leaving the record out of the output does not help: rebuild only.
    on_input = F.old_verifier_hint("REJECTED: UnknownSection -- unknown section type 44", refused_input=True)
    assert "before 1.20.0" in on_input and "rebuild" in on_input and "--no-origin" not in on_input
    assert F.old_verifier_hint("REJECTED: UnknownSection -- unknown section type 45", refused_input=True) == ""


def test_the_format_module_names_the_section():
    """tools/sslm_format.py mirrors include/superslm/artifact.h in the type's value. Its dtype (Raw) is what
    `expected_dtype` answers for every type it does not name, so it is graded where it can be wrong: `origin_of`
    requires a Raw descriptor on every record a tool wrote."""
    assert F.SectionType.BASE_ORIGIN == BASE_ORIGIN
    header = (TOOLS_DIR.parent / "include" / "superslm" / "artifact.h").read_text(encoding="utf-8")
    assert "BaseOrigin = 44" in header


# ---- the C++ loader on the tool's output (SSLM_VERIFY) -----------------------------------------------------

def _verifier():
    """SSLM_VERIFY, else the build/ paths tests/t3094-multicommand-s0/converter-v2/test_cv2_attach_origin.py
    searches (the cloud's converter job builds build/sslm_verify and sets no variable)."""
    build = TOOLS_DIR.parent / "build"
    candidates = [os.environ.get("SSLM_VERIFY")] + [str(build / p) for p in (
        "sslm_verify", "Release/sslm_verify", "sslm_verify.exe", "Release/sslm_verify.exe")]
    found = next((c for c in candidates if c and Path(c).is_file()), None)
    if found is None:
        pytest.skip("sslm_verify not built (set SSLM_VERIFY, or cmake --build build --target sslm_verify)")
    return found


def _verify(verifier, artifact, tmp_path):
    return subprocess.run([verifier, str(artifact), str(tmp_path / (artifact.name + ".manifest.json"))],
                          capture_output=True, text=True, timeout=600)


_REAL_BASE = []


def _real_base(tmp_path):
    """A complete synthetic model (the T-2199 S8 fixture), which the verifier accepts on its own. Its sections are
    built once per run."""
    if not _REAL_BASE:
        sys.path.insert(0, str(TOOLS_DIR / "reference_pipeline"))
        import convert_model as CM
        import pipeline as PL
        import _t2199_s8_synthetic_full_model_fixture as S8
        from dataclasses import replace
        model = PL.fixture_model(S8.build_config())
        # As tests/t3094-multicommand-s0/converter-v2/cv2_attach_fixtures.py builds its base: without the QK-norm
        # gains.
        norm = (".q_norm.gain", ".k_norm.gain")
        model = replace(model, weights={k: v for k, v in model.weights.items() if not k.endswith(norm)},
                        weight_scales={k: v for k, v in model.weight_scales.items() if not k.endswith(norm)})
        _REAL_BASE.extend([CM.build_sections(model)[0], CM.artifact_flags_for_model(model)])
    sections, flags = _REAL_BASE
    return write(tmp_path / "model.sslm", sections, flags=flags), sections, flags


def test_the_verifier_accepts_the_record_and_names_it(tmp_path):
    verifier = _verifier()
    base, sections, flags = _real_base(tmp_path)
    control = _verify(verifier, base, tmp_path)
    assert control.returncode == 0, control.stdout[-400:] + control.stderr[-400:]
    carrying = write(tmp_path / "carrying.sslm",
                     sections + [F.Section(BASE_ORIGIN, org1([read(base)[2], fake_hash(1)]), dtype=F.Dtype.RAW)], flags)
    result = _verify(verifier, carrying, tmp_path)
    assert result.returncode == 0, result.stdout[-400:] + result.stderr[-400:]
    assert "BaseOrigin" in (tmp_path / "carrying.sslm.manifest.json").read_text(encoding="utf-8")


@pytest.mark.parametrize("name,payload", [
    ("magic", org1([fake_hash(1)], magic=b"ORG2")),
    ("version", org1([fake_hash(1)], version=2)),
    ("count 0", org1([], count=0)),
    ("count 17", org1([fake_hash(i) for i in range(17)])),
    ("reserved", org1([fake_hash(1)], reserved=1)),
    ("short by one", org1([fake_hash(1)])[:-1]),
    ("long by one", org1([fake_hash(1)]) + b"\x00"),
    ("a repeated hash", org1([fake_hash(1), fake_hash(1)])),
    ("empty", b""),
    ("count over the bytes", org1([fake_hash(1)], count=2)),
    ("count 1 over two hashes", org1([fake_hash(1), fake_hash(2)], count=1)),
    ("version 0", org1([fake_hash(1)], version=0)),
    ("version 0x101", org1([fake_hash(1)], version=0x101)),
    ("version 0x01000001", org1([fake_hash(1)], version=0x01000001)),
    ("count 0x101 over one hash", org1([fake_hash(1)], count=0x101)),
    ("count 0x10001 over one hash", org1([fake_hash(1)], count=0x10001)),
    ("count 0x01000001 over one hash", org1([fake_hash(1)], count=0x01000001)),
    ("reserved 0x100", org1([fake_hash(1)], reserved=0x100)),
    ("reserved 0x01000000", org1([fake_hash(1)], reserved=0x01000000)),
    ("a repeated hash, second and third of three", org1([fake_hash(1), fake_hash(2), fake_hash(2)])),
    ("a repeated hash, the last two of sixteen", org1([fake_hash(i) for i in range(15)] + [fake_hash(14)])),
], ids=lambda v: v.replace(" ", "-") if isinstance(v, str) else "")
def test_the_verifier_refuses_a_malformed_record(tmp_path, name, payload):
    """The refusal is named after the record, on stderr and in the manifest the verifier writes (the diagnostic
    alone would not show that: every parser reason starts with the word BaseOrigin)."""
    verifier = _verifier()
    base, sections, flags = _real_base(tmp_path)
    bad = write(tmp_path / "bad.sslm", sections + [F.Section(BASE_ORIGIN, payload, dtype=F.Dtype.RAW)], flags)
    result = _verify(verifier, bad, tmp_path)
    assert result.returncode != 0, name
    assert "REJECTED: BaseOriginRejected" in result.stderr, result.stdout[-300:] + result.stderr[-300:]
    manifest = json.loads((tmp_path / "bad.sslm.manifest.json").read_text(encoding="utf-8"))
    assert manifest["status"] == "REJECTED" and manifest["reject_status"] == "BaseOriginRejected", manifest
    assert manifest["diagnostic"], manifest


# ---- the fixture builders that copy a base's sections ---------------------------------------------------------

def test_the_dgc_fixture_tool_extends_the_record(tmp_path):
    """t2199_b0_prepare_artifact.py changes no weight, so its output lists its input: the input's list, then the
    input's hash, written last. --no-origin writes none and drops an inherited one."""
    tool = TOOLS_DIR / "t2199_b0_prepare_artifact.py"

    def prepare(source, out, *extra):
        result = subprocess.run([sys.executable, str(tool), "--input", str(source), "--output", str(out), *extra],
                                capture_output=True, text=True, timeout=600, cwd=str(TOOLS_DIR))
        return result

    def kept(path):
        return [s for s in read(path)[0] if s[0] not in (BASE_ORIGIN, F.SectionType.DAMPED_GREEDY_CONSTANTS)]

    plain = write(tmp_path / "plain.sslm", base_sections())
    out = tmp_path / "out.sslm"
    assert prepare(plain, out).returncode == 0
    assert origin_of(out) == [read(plain)[2]]
    assert kept(out) == read(plain)[0]
    assert [s[0] for s in read(out)[0]][-2:] == [F.SectionType.DAMPED_GREEDY_CONSTANTS, BASE_ORIGIN]
    assert read(out)[1] == F.DAMPED_GREEDY_CONSTANTS_FLAG

    carrying = write(tmp_path / "carrying.sslm",
                     [F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW)] + base_sections())
    out2 = tmp_path / "out2.sslm"
    assert prepare(carrying, out2).returncode == 0
    assert origin_of(out2) == [fake_hash(1), read(carrying)[2]]
    assert [s[0] for s in read(out2)[0]].count(BASE_ORIGIN) == 1 and read(out2)[0][-1][0] == BASE_ORIGIN
    assert kept(out2) == [s for s in read(carrying)[0] if s[0] != BASE_ORIGIN]

    out3 = tmp_path / "out3.sslm"
    assert prepare(carrying, out3, "--no-origin").returncode == 0
    assert origin_of(out3) == [] and kept(out3) == kept(out2)

    bad = write(tmp_path / "bad.sslm",
                base_sections([F.Section(BASE_ORIGIN, org1([fake_hash(1), fake_hash(1)]), dtype=F.Dtype.RAW)]))
    out4 = tmp_path / "out4.sslm"
    refused = prepare(bad, out4)
    assert refused.returncode != 0 and not out4.exists()
    assert "base origin record cannot be written" in refused.stderr, refused.stderr[-400:]


def test_the_schema_fixture_tool_extends_the_record(tmp_path, monkeypatch):
    """t2132_build_g5_fixture.py's `main`, with its tokenizer reads and schema compiles replaced (the record does
    not depend on them): the output lists the base, written last after the schema masks."""
    import t2132_build_g5_fixture as G5

    class Pages:
        transitions, start, accepting = {}, 0, {0}

        def page(self, state):
            return bytes(1)

    monkeypatch.setattr(G5, "_real_vocab", lambda ckpt, vocab_size: [bytes([i]) for i in range(vocab_size)])
    monkeypatch.setattr(G5, "_real_special_ids", lambda ckpt: frozenset())
    monkeypatch.setattr(G5.SC, "compile_schema_to_mask_pages", lambda schema, vocab, special_ids: Pages())
    config = F.Section(F.SectionType.CONFIG, b"CFG1" + bytes(28) + struct.pack("<I", 8) + bytes(28))
    carrying = write(tmp_path / "carrying.sslm", [config] + base_sections()[1:] + [
        F.Section(BASE_ORIGIN, org1([fake_hash(1)]), dtype=F.Dtype.RAW)], flags=F.OPTION_G_FUSED_K_LANDING_FLAG)

    def build(out, *extra):
        monkeypatch.setattr(sys, "argv", ["t2132_build_g5_fixture.py", "--base", str(carrying), "--ckpt", "unused",
                                          "--out", str(out), *extra])
        assert G5.main() == 0
        return out

    out = build(tmp_path / "out.sslm")
    assert origin_of(out) == [fake_hash(1), read(carrying)[2]]
    assert [s[0] for s in read(out)[0]][-2:] == [F.SectionType.SCHEMA_MASKS, BASE_ORIGIN]
    assert read(out)[1] == F.OPTION_G_FUSED_K_LANDING_FLAG
    untouched = [s for s in read(carrying)[0] if s[0] != BASE_ORIGIN]
    assert [s for s in read(out)[0] if s[0] not in (BASE_ORIGIN, F.SectionType.SCHEMA_MASKS)] == untouched
    plain = build(tmp_path / "plain.sslm", "--no-origin")
    assert origin_of(plain) == []
    assert [s for s in read(plain)[0] if s[0] != F.SectionType.SCHEMA_MASKS] == untouched


# ---- a base that is not the file its stored hash names -----------------------------------------------------------

def _weights_span(data):
    count, = struct.unpack_from("<I", data, 12)
    for i in range(count):
        s_type, _, off, size = struct.unpack_from("<IIQQ", data, 64 + 40 * i)
        if s_type == F.SectionType.WEIGHTS:
            return off, size
    raise AssertionError("no Weights section")


def _damage(path, how):
    """Rewrites the sealed file at `path` as a copy no loader opens. "weight byte": one byte inside the Weights
    section flipped under the old stored hash. "length": one byte appended and the file sealed again over its new
    bytes, with the header's file_bytes left at the old length (so the hash matches and the length alone is wrong)."""
    data = bytearray(path.read_bytes())
    if how == "weight byte":
        off, size = _weights_span(data)
        data[off + size // 2] ^= 0x01
    else:
        assert how == "length"
        data += bytes(1)
        data[32:64] = bytes(32)
        data[32:64] = hashlib.sha256(data).digest()
    path.write_bytes(data)
    return path


DAMAGE = [("weight byte", "stored integrity hash does not match"), ("length", "the header says")]


@pytest.mark.parametrize("how,reason", DAMAGE, ids=[d[0].replace(" ", "-") for d in DAMAGE])
def test_the_tokenizer_tool_refuses_a_damaged_base(tmp_path, tok, how, reason):
    """sslm_attach_tokenizer.py runs the same check (sslm_format.check_intact) on both inputs, with and without
    --no-origin: it writes nothing from a base that is not the file its header describes."""
    bad = _damage(write(tmp_path / "bad.sslm", base_sections()), how)
    for extra in ((), ("--no-origin",)):
        out = tmp_path / "out.sslm"
        result = run(bad, tok, out, *extra)
        assert result.returncode != 0 and not out.exists(), extra
        assert "REFUSED" in result.stderr and reason in result.stderr, result.stderr[-400:]
    assert origin_of(attached(write(tmp_path / "intact.sslm", base_sections()), tok, tmp_path / "control.sslm")) != []


@pytest.mark.parametrize("how,reason", DAMAGE, ids=[d[0].replace(" ", "-") for d in DAMAGE])
def test_the_dgc_fixture_tool_refuses_a_damaged_base(tmp_path, how, reason):
    """t2199_b0_prepare_artifact.py lists its input's stored hash, so it refuses an input that hash does not name:
    the output would be a sealed file with the damaged weights and a record that lets an adapter converted against
    the intact file load on them. The same sections undamaged are the control. --no-origin does not check the
    input: it copies the damaged bytes and seals them under a new hash with no record, so nothing is claimed."""
    tool = TOOLS_DIR / "t2199_b0_prepare_artifact.py"

    def prepare(source, out, *extra):
        return subprocess.run([sys.executable, str(tool), "--input", str(source), "--output", str(out), *extra],
                              capture_output=True, text=True, timeout=600, cwd=str(TOOLS_DIR))

    intact = write(tmp_path / "intact.sslm", base_sections())
    intact_hash = read(intact)[2]
    control = tmp_path / "control-out.sslm"
    assert prepare(intact, control).returncode == 0 and origin_of(control) == [intact_hash]

    bad = _damage(write(tmp_path / "bad.sslm", base_sections()), how)
    assert bad.read_bytes() != intact.read_bytes()
    assert (bad.read_bytes()[32:64] == intact_hash) == (how == "weight byte")  # the stored hash still names the intact file
    out = tmp_path / "out.sslm"
    refused = prepare(bad, out)
    assert refused.returncode != 0 and not out.exists(), refused.stdout[-300:]
    assert "base origin record cannot be written" in refused.stderr and reason in refused.stderr, refused.stderr[-400:]

    dropped = tmp_path / "dropped.sslm"
    assert prepare(bad, dropped, "--no-origin").returncode == 0
    assert origin_of(dropped) == [] and read(dropped)[2] != intact_hash
    if how == "weight byte":
        weights = [s[4] for s in read(dropped)[0] if s[0] == F.SectionType.WEIGHTS]
        assert weights != [s[4] for s in read(intact)[0] if s[0] == F.SectionType.WEIGHTS]


@pytest.mark.parametrize("how,reason", DAMAGE, ids=[d[0].replace(" ", "-") for d in DAMAGE])
def test_the_schema_fixture_tool_refuses_a_damaged_base(tmp_path, monkeypatch, how, reason):
    """t2132_build_g5_fixture.py's `main` on the same two damaged bases: refused with no output, beside an intact
    control; --no-origin copies the damaged bytes into a sealed file with no record."""
    import t2132_build_g5_fixture as G5

    class Pages:
        transitions, start, accepting = {}, 0, {0}

        def page(self, state):
            return bytes(1)

    monkeypatch.setattr(G5, "_real_vocab", lambda ckpt, vocab_size: [bytes([i]) for i in range(vocab_size)])
    monkeypatch.setattr(G5, "_real_special_ids", lambda ckpt: frozenset())
    monkeypatch.setattr(G5.SC, "compile_schema_to_mask_pages", lambda schema, vocab, special_ids: Pages())
    config = F.Section(F.SectionType.CONFIG, b"CFG1" + bytes(28) + struct.pack("<I", 8) + bytes(28))
    sections = [config] + base_sections()[1:]

    def build(base, out, *extra):
        monkeypatch.setattr(sys, "argv", ["t2132_build_g5_fixture.py", "--base", str(base), "--ckpt", "unused",
                                          "--out", str(out), *extra])
        return G5.main()

    intact = write(tmp_path / "intact.sslm", sections)
    intact_hash = read(intact)[2]
    control = tmp_path / "control-out.sslm"
    assert build(intact, control) == 0 and origin_of(control) == [intact_hash]

    bad = _damage(write(tmp_path / "bad.sslm", sections), how)
    assert bad.read_bytes() != intact.read_bytes()
    assert (bad.read_bytes()[32:64] == intact_hash) == (how == "weight byte")  # the stored hash still names the intact file
    out = tmp_path / "out.sslm"
    with pytest.raises(SystemExit) as refused:
        build(bad, out)
    assert not out.exists()
    assert "base origin record cannot be written" in str(refused.value) and reason in str(refused.value)

    dropped = tmp_path / "dropped.sslm"
    assert build(bad, dropped, "--no-origin") == 0
    assert origin_of(dropped) == [] and read(dropped)[2] != intact_hash
