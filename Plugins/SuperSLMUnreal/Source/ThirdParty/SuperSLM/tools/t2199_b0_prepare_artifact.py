"""Add B0's explicitly selected DGC1 source scale to a copy of an existing model artifact.

Every section of the input is copied as it is, so the output also carries a base origin record (1.20.0;
docs/sslm_format.md, "Base origin record"): the input's own list if it has one, then the input's integrity
hash, written last. An adapter converted against the input then loads on the output. `--no-origin` writes no
record and drops an inherited one, for a file that must load on an engine before 1.20.0.

When it writes the record, the tool refuses an input whose stored integrity hash does not match its bytes, or
whose header length is not the file's: the record would list a hash that names other contents, and an adapter
converted against the intact file would load on the damaged weights. With `--no-origin` the input is not
checked: its bytes are copied and sealed under a new hash, as before 1.20.0, and the output lists no ancestor.
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

import sslm_format as F


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--scale-m", type=int, default=2883584,
                        help="source mantissa; default derives (q_ln2,q_b,q_c)=(493,964,487361)")
    parser.add_argument("--scale-e", type=int, default=-36)
    parser.add_argument("--no-origin", action="store_true",
                        help="write no base origin record (and drop the input's)")
    args = parser.parse_args()

    header = F.read_header(args.input)
    if any(s["type"] == F.SectionType.DAMPED_GREEDY_CONSTANTS for s in header["sections"]):
        raise RuntimeError(f"{args.input}: already carries a DampedGreedyConstants section")
    # No weight-bearing section changes, so the input's origin record is extended, not carried as it is.
    try:
        sections = F.sections_for_derived_file(header, [F.Section(
            F.SectionType.DAMPED_GREEDY_CONSTANTS,
            struct.pack("<qi", args.scale_m, args.scale_e), alignment=64)], origin=not args.no_origin)
    except ValueError as error:
        raise RuntimeError(f"{args.input}: the base origin record cannot be written: {error}") from error
    old_flags = struct.unpack_from("<I", header["data"], 16)[0]
    args.output.parent.mkdir(parents=True, exist_ok=True)
    fingerprint = F.write_artifact(
        args.output, sections, flags=old_flags | F.DAMPED_GREEDY_CONSTANTS_FLAG)
    print(f"wrote {args.output}")
    print(f"fingerprint {fingerprint}")
    print(f"DGC1 m={args.scale_m} e={args.scale_e}; expected q=(493,964,487361)")


if __name__ == "__main__":
    main()
