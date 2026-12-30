"""Write `.sslm` v1 artifacts from Python (build-time converter tooling).

Byte-for-byte mirror of the runtime C++ loader's format (docs/sslm_format.md,
include/superslm/artifact.h): little-endian, 64-byte header, 40-byte section
descriptors, aligned sections, SHA-256 integrity over the whole file with the hash
field zeroed. A file produced here must load `Ok` in the C++ loader and reproduce the
same fingerprint. Python ships nothing — this is offline tooling (SuperSLM_Plan.md §11).
"""

import hashlib
import struct
from dataclasses import dataclass, field

# v2 (S2.4): adds the required SigmoidLut (SIL1) section — no i-exp-sigmoid fallback once
# C10 is the LUT (D-SLM68), so v1 and v2 artifacts are mutually rejected by the version check.
ARTIFACT_FORMAT_VERSION = 2
HEADER_BYTES = 64
SECTION_DESC_BYTES = 40
MAX_SECTIONS = 4096
INTEGRITY_HASH_OFFSET = 32
INTEGRITY_HASH_BYTES = 32
MAGIC = b"SSLM"

# T-1894 (T-1822 design Sec31.2.1, round 4/D-SLM2423): the header `flags`
# field's own first reserved bit -- byte-for-byte mirror of
# `superslm::kOptionGFusedKLandingFlag` (include/superslm/artifact.h).
# Selects Option-G fused post-RoPE K landing; every other bit stays reserved
# (the C++ loader rejects any unknown bit, `artifact.cpp`'s
# `kKnownArtifactFlagsMask`).
OPTION_G_FUSED_K_LANDING_FLAG = 0x1
# T-2199 / D-SLM3794: artifact-carried damped-greedy scale constants (DGC1).
DAMPED_GREEDY_CONSTANTS_FLAG = 0x2
QK_NORM_FUSED_K_CHANNEL_TABLE_FLAG = 0x4


class SectionType:
    CONFIG = 0
    PROVENANCE = 1
    WEIGHTS = 2
    BIASES = 3
    ROPE_TABLES = 4
    SCALES = 5
    WEIGHT_SCALES = 6
    COMPOSITION_CONSTANTS = 7
    KV_LANDING_SCALES = 8
    KV_LANDING_RECIPROCALS = 9
    CALIBRATION = 10
    GOLDEN_HASHES = 11
    SIGMOID_LUT = 12    # S2: fixed-point SiLU sigmoid LUT (SIL1 fixed table); required from v2
    TOKENIZER = 20      # S1: byte-BPE vocab + merges + special tokens (self-contained blob)
    CHAT_TEMPLATE = 21  # S1: chat template + special-token metadata (JSON)
    UNICODE_TABLES = 22 # S1: pinned NFC + property-class tables (self-contained blob)
    SCHEMA_MASKS = 30
    # T-2046 (design §24.2, D-SLM3159): mirrors include/superslm/artifact.h's SslmSectionType --
    # B0b's own section types (T-2021/T-2029), never referenced from the Python writer side until
    # this fold's adapter-artifact writer needed to emit them.
    DELTA_FOLD_SCALES = 40
    U_FOLD_SCALES = 41
    DAMPED_GREEDY_CONSTANTS = 42
    QK_CHANNEL_TABLE = 43
    # 1.20.0 (D-SLM8601): the base origin record, ORG1 -- the integrity hashes of the files an
    # artifact was derived from by adding sections, oldest first (docs/sslm_format.md "Base origin record").
    # Written by the tools that copy a base's sections and leave its weights as they are: the attach
    # tools (sslm_attach_tokenizer.py, sslm_attach_schema.py) and the two fixture builders that
    # add a section to a base (sections_for_derived_file below).
    BASE_ORIGIN = 44


class Dtype:
    RAW = 0
    INT8 = 1
    INT32 = 2
    INT64 = 3
    UINT8 = 4
    FLOAT32 = 5
    FLOAT64 = 6


# The dtype every section type must carry (mirrors ExpectedDtype in the C++ loader;
# the loader rejects a mismatch with SectionDtypeMismatch).
EXPECTED_DTYPE = {
    SectionType.WEIGHTS: Dtype.INT8,
    SectionType.BIASES: Dtype.INT64,  # BIA1: C28 dynamic-bias codes reach ~10^14 at q_b=30
    SectionType.WEIGHT_SCALES: Dtype.INT32,  # WSC1 tensor manifest of (identity,mult,shift) fold ops
    SectionType.SIGMOID_LUT: Dtype.INT32,    # SIL1 fixed table of int32 Q15 nodes (int16 unsafe: 32768 > INT16_MAX)
    SectionType.ROPE_TABLES: Dtype.INT64,
    # T-2046 (design §24.2): mirrors src/artifact.cpp's ExpectedDtype -- both DFS1/UFS1 manifests
    # of (identity,mult,exponent) triples are Int32, exactly like WSC1's own fold-op manifest.
    SectionType.DELTA_FOLD_SCALES: Dtype.INT32,
    SectionType.U_FOLD_SCALES: Dtype.INT32,
    SectionType.QK_CHANNEL_TABLE: Dtype.INT64,
}  # everything else -> RAW


def expected_dtype(section_type):
    return EXPECTED_DTYPE.get(section_type, Dtype.RAW)


@dataclass
class Section:
    type: int
    data: bytes
    dtype: int = None            # defaults to the type's required dtype
    elem_count: int = None       # defaults to len(data) // dtype_size
    alignment: int = 64

    def __post_init__(self):
        if self.dtype is None:
            self.dtype = expected_dtype(self.type)


_DTYPE_SIZE = {Dtype.RAW: 1, Dtype.INT8: 1, Dtype.INT32: 4, Dtype.INT64: 8,
               Dtype.UINT8: 1, Dtype.FLOAT32: 4, Dtype.FLOAT64: 8}


def _align_up(v, a):
    return v if a == 0 else (v + (a - 1)) // a * a


def build_artifact(sections, flags=0):
    """Serialize `sections` into `.sslm` bytes. Sections are placed in table order,
    each aligned to its own alignment, immediately after the section table.

    T-1894 (design Sec31.2.1, round 4/D-SLM2423): `flags` defaults to 0,
    preserving every existing caller's own output byte-for-byte. Pass
    `OPTION_G_FUSED_K_LANDING_FLAG` to produce an artifact whose header asks
    for Option-G's fused K-landing order (the same field
    `SslmArtifact::OptionGFusedKLandingEnabled()` reads at load time)."""
    if len(sections) > MAX_SECTIONS:
        raise ValueError(f"{len(sections)} sections > MAX_SECTIONS {MAX_SECTIONS}")

    table_end = HEADER_BYTES + len(sections) * SECTION_DESC_BYTES
    placed = []
    cursor = table_end
    for s in sections:
        dsize = _DTYPE_SIZE[s.dtype]
        if len(s.data) % dsize != 0:
            raise ValueError(f"section type {s.type}: {len(s.data)} bytes not a multiple of dtype size {dsize}")
        elem_count = s.elem_count if s.elem_count is not None else len(s.data) // dsize
        if elem_count * dsize != len(s.data):
            raise ValueError(f"section type {s.type}: elem_count {elem_count} * {dsize} != {len(s.data)}")
        off = _align_up(cursor, s.alignment)
        placed.append((s, off, elem_count))
        cursor = off + len(s.data)

    file_bytes = cursor
    buf = bytearray(file_bytes)

    buf[0:4] = MAGIC
    struct.pack_into("<I", buf, 4, ARTIFACT_FORMAT_VERSION)
    struct.pack_into("<I", buf, 8, HEADER_BYTES)
    struct.pack_into("<I", buf, 12, len(sections))
    struct.pack_into("<I", buf, 16, flags)   # flags
    struct.pack_into("<I", buf, 20, 0)   # reserved0
    struct.pack_into("<Q", buf, 24, file_bytes)
    # integrity hash [32:64] left zero for now

    for i, (s, off, elem_count) in enumerate(placed):
        row = HEADER_BYTES + i * SECTION_DESC_BYTES
        struct.pack_into("<I", buf, row + 0, s.type)
        struct.pack_into("<I", buf, row + 4, s.dtype)
        struct.pack_into("<Q", buf, row + 8, off)
        struct.pack_into("<Q", buf, row + 16, len(s.data))
        struct.pack_into("<Q", buf, row + 24, elem_count)
        struct.pack_into("<I", buf, row + 32, s.alignment)
        struct.pack_into("<I", buf, row + 36, 0)  # reserved
        buf[off:off + len(s.data)] = s.data

    # Integrity: SHA-256 over the whole file with the 32 hash bytes treated as zero.
    digest = hashlib.sha256(buf).digest()  # buf's hash field is currently zero
    buf[INTEGRITY_HASH_OFFSET:INTEGRITY_HASH_OFFSET + INTEGRITY_HASH_BYTES] = digest
    return bytes(buf), digest.hex()


def write_artifact(path, sections, flags=0):
    data, fingerprint = build_artifact(sections, flags=flags)
    with open(path, "wb") as f:
        f.write(data)
    return fingerprint


# T-2046 (design §24.2 D-SLM3161/D-SLM3158): a minimal reader, the writer's own mirror image --
# `build_artifact`'s own byte layout, read back directly, without needing the C++ loader from
# Python. Used by the adapter artifact writer to copy the bound base artifact's own CFG1 bytes
# byte-for-byte and to read its RawIntegrityHash for ADP1's own base_artifact_hash field.

def read_header(path):
    """The header + section table of a v2 `.sslm` at `path`, plus the raw file bytes."""
    with open(path, "rb") as f:
        data = f.read()
    if data[0:4] != MAGIC:
        raise ValueError(f"{path}: not an .sslm file (bad magic)")
    version, header_bytes, section_count, flags, _reserved0 = struct.unpack_from("<IIIII", data, 4)
    file_bytes, = struct.unpack_from("<Q", data, 24)
    integrity_hash = bytes(data[INTEGRITY_HASH_OFFSET:INTEGRITY_HASH_OFFSET + INTEGRITY_HASH_BYTES])
    sections = []
    for i in range(section_count):
        row = header_bytes + i * SECTION_DESC_BYTES
        s_type, s_dtype = struct.unpack_from("<II", data, row)
        off, byte_size, elem_count = struct.unpack_from("<QQQ", data, row + 8)
        alignment, _reserved = struct.unpack_from("<II", data, row + 32)
        sections.append({"type": s_type, "dtype": s_dtype, "offset": off,
                         "byte_size": byte_size, "elem_count": elem_count, "alignment": alignment})
    return {"version": version, "flags": flags, "file_bytes": file_bytes,
           "integrity_hash": integrity_hash,
           "sections": sections, "data": data}


# --- BaseOrigin / ORG1 (1.20.0, D-SLM8601) -- mirrors include/superslm/model.h's ParseBaseOrigin ---

BASE_ORIGIN_MAGIC = b"ORG1"
BASE_ORIGIN_VERSION = 1
BASE_ORIGIN_MAX_ANCESTORS = 16
BASE_ORIGIN_HEADER_BYTES = 16


def serialize_base_origin(hashes):
    """The ORG1 payload listing `hashes` (32-byte integrity hashes, oldest first)."""
    hashes = [bytes(h) for h in hashes]
    if not 1 <= len(hashes) <= BASE_ORIGIN_MAX_ANCESTORS:
        raise ValueError(f"a base origin record lists 1 to {BASE_ORIGIN_MAX_ANCESTORS} hashes, not {len(hashes)}")
    if any(len(h) != INTEGRITY_HASH_BYTES for h in hashes):
        raise ValueError("a base origin hash is not 32 bytes")
    if len(set(hashes)) != len(hashes):
        raise ValueError("a base origin record lists a hash twice")
    return (BASE_ORIGIN_MAGIC + struct.pack("<III", BASE_ORIGIN_VERSION, len(hashes), 0) + b"".join(hashes))


def parse_base_origin(data):
    """The hashes an ORG1 payload lists, oldest first. Raises ValueError on everything the runtime
    refuses: magic, version, a count outside 1..16, a non-zero reserved word, a size other than
    16 + 32 x count, a hash listed twice."""
    data = bytes(data)
    if len(data) < BASE_ORIGIN_HEADER_BYTES:
        raise ValueError("the base origin record is shorter than its 16-byte header")
    if data[:4] != BASE_ORIGIN_MAGIC:
        raise ValueError("the base origin record's magic is not ORG1")
    version, count, reserved = struct.unpack_from("<III", data, 4)
    if version != BASE_ORIGIN_VERSION:
        raise ValueError(f"unsupported base origin record version {version}")
    if not 1 <= count <= BASE_ORIGIN_MAX_ANCESTORS:
        raise ValueError(f"the base origin record's count is {count}, not 1 to {BASE_ORIGIN_MAX_ANCESTORS}")
    if reserved != 0:
        raise ValueError("the base origin record's reserved word is not zero")
    if len(data) != BASE_ORIGIN_HEADER_BYTES + INTEGRITY_HASH_BYTES * count:
        raise ValueError(f"the base origin record is {len(data)} bytes, not 16 + 32 x {count}")
    hashes = [data[BASE_ORIGIN_HEADER_BYTES + INTEGRITY_HASH_BYTES * i:
                   BASE_ORIGIN_HEADER_BYTES + INTEGRITY_HASH_BYTES * (i + 1)] for i in range(count)]
    if len(set(hashes)) != count:
        raise ValueError("the base origin record lists a hash twice")
    return hashes


def derived_base_origin(base_origin_payloads, base_integrity_hash):
    """The ORG1 payload for a file derived from a base by adding sections: the base's own list, if
    it carries a record (`base_origin_payloads`: the payload of each BASE_ORIGIN section of the
    base, so normally none or one), then the base's integrity hash. Raises ValueError when the
    base carries more than one record or a malformed one, or when its list is already
    BASE_ORIGIN_MAX_ANCESTORS long."""
    payloads = list(base_origin_payloads)
    if len(payloads) > 1:
        raise ValueError(f"the base carries {len(payloads)} base origin records, expected at most one")
    inherited = parse_base_origin(payloads[0]) if payloads else []
    if len(inherited) >= BASE_ORIGIN_MAX_ANCESTORS:
        raise ValueError(f"the base's origin record already lists {BASE_ORIGIN_MAX_ANCESTORS} files, the most "
                         f"a record holds; pass --no-origin to write the output without a record")
    return serialize_base_origin(inherited + [bytes(base_integrity_hash)])


def base_origin_payloads(header):
    """The payload of each BASE_ORIGIN section of a file read with `read_header`, in table order.
    Raises ValueError when such a section's descriptor is one the container forbids, so that no
    loader opens the file: a dtype other than Raw, a non-zero descriptor reserved word, or an
    element count other than the byte size."""
    data = header["data"]
    header_bytes, = struct.unpack_from("<I", data, 8)
    payloads = []
    for i, s in enumerate(header["sections"]):
        if s["type"] != SectionType.BASE_ORIGIN:
            continue
        reserved, = struct.unpack_from("<I", data, header_bytes + i * SECTION_DESC_BYTES + 36)
        if s["dtype"] != Dtype.RAW:
            raise ValueError(f"the base origin section's dtype is {s['dtype']}, not Raw")
        if reserved != 0:
            raise ValueError("the base origin section's descriptor reserved word is not zero")
        if s["elem_count"] != s["byte_size"]:
            raise ValueError(f"the base origin section's element count is {s['elem_count']}, not its "
                             f"byte size {s['byte_size']}")
        payloads.append(bytes(data[s["offset"]:s["offset"] + s["byte_size"]]))
    return payloads


def check_intact(header):
    """Raises ValueError unless a file read with `read_header` is the file its header describes: its
    `file_bytes` is its length, its stored integrity hash is the SHA-256 of its bytes with the hash
    field zeroed, and no section runs past its end. The stored hash names a file's contents only
    when this holds, so every tool that lists a base's hash in a base origin record checks it first."""
    data = header["data"]
    if header["file_bytes"] != len(data):
        raise ValueError(f"the header says {header['file_bytes']} bytes, the file has {len(data)}")
    zeroed = bytearray(data)
    zeroed[INTEGRITY_HASH_OFFSET:INTEGRITY_HASH_OFFSET + INTEGRITY_HASH_BYTES] = bytes(INTEGRITY_HASH_BYTES)
    if hashlib.sha256(zeroed).digest() != header["integrity_hash"]:
        raise ValueError("the stored integrity hash does not match the file's bytes")
    for s in header["sections"]:
        if s["offset"] + s["byte_size"] > len(data):
            raise ValueError(f"a section of type {s['type']} runs past the end of the file")


def sections_for_derived_file(header, added, origin=True):
    """The sections of a file derived from a base (read with `read_header`) by adding `added`: every
    section of the base except its BASE_ORIGIN one, each as it is (type, dtype, element count,
    alignment, bytes), then `added`, then, when `origin`, the record `derived_base_origin` gives.

    With `origin`, the base must be intact (`check_intact`): the record lists the base's stored hash,
    and that hash names the copied bytes only when it matches them. A base with a damaged byte under
    its old hash is refused, because its record would let an adapter converted against the intact
    file load on different weights.

    `origin` False writes no record, does not read the base's, and does not check the base: a damaged
    base is copied and sealed under a new hash, as these tools did before 1.20.0. That output claims
    no ancestor, so no adapter converted against another file loads on it.

    This is for a tool that keeps every weight-bearing section of the base byte for byte, which is
    what makes the record true. A tool that changes one writes no record (docs/sslm_format.md,
    "Base origin record"). Raises ValueError as `check_intact`, `base_origin_payloads` and
    `derived_base_origin` do."""
    if origin:
        check_intact(header)
    record = derived_base_origin(base_origin_payloads(header), header["integrity_hash"]) if origin else None
    data = header["data"]
    sections = [Section(s["type"], bytes(data[s["offset"]:s["offset"] + s["byte_size"]]), dtype=s["dtype"],
                        elem_count=s["elem_count"], alignment=s["alignment"])
                for s in header["sections"] if s["type"] != SectionType.BASE_ORIGIN]
    sections += list(added)
    if record is not None:
        sections.append(Section(SectionType.BASE_ORIGIN, record))
    return sections


def old_verifier_hint(verifier_output, refused_input=False):
    """What to add to a refusal when a verifier's own output shows it was built before 1.20.0: such an
    sslm_verify refuses the base origin record as an unknown section type. Empty otherwise.
    `refused_input`: the file refused is the tool's input, a base that already carries the record,
    so leaving the record out of the output does not help and the advice is to rebuild alone."""
    if f"unknown section type {SectionType.BASE_ORIGIN}" in verifier_output:
        hint = (" -- this sslm_verify was built before 1.20.0 and does not know the base origin record "
                "(section type 44): rebuild it from this tree")
        return hint if refused_input else hint + ", or pass --no-origin to write a file without the record"
    return ""


def read_section_bytes(path, section_type):
    """The raw bytes of the first section of `section_type` in the `.sslm` at `path`, or `None`
    if absent."""
    h = read_header(path)
    for s in h["sections"]:
        if s["type"] == section_type:
            off, size = s["offset"], s["byte_size"]
            return bytes(h["data"][off:off + size])
    return None


def raw_integrity_hash(path):
    """The artifact's own stored 32-byte integrity hash -- literally the header bytes at
    `[INTEGRITY_HASH_OFFSET : +INTEGRITY_HASH_BYTES]` (`build_artifact`'s own write target),
    the identical value `SslmArtifact::RawIntegrityHash()` exposes -- not a recomputation."""
    with open(path, "rb") as f:
        f.seek(INTEGRITY_HASH_OFFSET)
        return f.read(INTEGRITY_HASH_BYTES)
