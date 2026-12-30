"""sslm_attach_tokenizer.py -- make one combined `.sslm` from a model artifact and a tokenizer artifact.

A model converted without its tokenizer (for example `qwen3-0.6b.sslm`) maps and configures, and then every
tokenize call is refused: "the artifact carries no tokenizer". The runtime takes one file, so the tokenizer has to
be in it. This command writes that file:

    python tools/sslm_attach_tokenizer.py --base model.sslm --tokenizer model-tokenizer.sslm --out combined.sslm
        [--verifier build/sslm_verify] [--force] [--no-origin]

The output holds every section of `--base` in its order, each with its own dtype, element count and alignment,
then the TOKENIZER, UNICODE_TABLES and CHAT_TEMPLATE sections of `--tokenizer`; the base's header flags are kept.

Base origin record (1.20.0). The output is a new file with a new integrity hash, and an adapter records the hash
of the base it was converted against. So the output also carries a BASE_ORIGIN section (type 44, 'ORG1'): the
base's own list if it has one, then the base's integrity hash. An adapter converted against the base, or against
any file in that list, then loads on the output (engine 1.20.0 and later). The record replaces the base's own
BASE_ORIGIN section and is written last. `--no-origin` writes no record and drops an inherited one: use it for a
file that must load on an engine before 1.20.0, which refuses the section type. A sequence save or a prefix blob
made on the base does not restore on the output either way: their model identity is the file's own hash.
Nothing else is taken from the tokenizer artifact (its own CONFIG and SIGMOID_LUT sections would collide with the
model's). This is the layout `t2139_build_combined_fixture.py` produces from a checkpoint.

Refusals (non-zero exit, the reason on stderr, and no file written at `--out`):
- `--out` names either input (always), or a file that already exists (unless `--force`);
- an input that is missing, is not an `.sslm`, is not artifact format version 2, or whose stored integrity hash
  does not match its bytes;
- an `--out` whose directory does not exist;
- a base that already carries a TOKENIZER, UNICODE_TABLES or CHAT_TEMPLATE section;
- a base whose BASE_ORIGIN section is malformed (its ORG1 payload, or a descriptor the format forbids: a dtype
  other than Raw, a non-zero reserved word, an element count that is not the byte size) or repeated, or already
  lists 16 files (unless `--no-origin`, which drops the section without reading it);
- a tokenizer artifact without all three;
- a `--verifier` that is missing or rejects the new artifact.

What it does not check: that the tokenizer is the one the model was trained with. The two artifacts carry nothing
that ties them together, so pairing a model with another model's tokenizer produces a file that loads and
tokenizes to the wrong ids. Give it the tokenizer converted from the same checkpoint.

The output is written to a temporary file beside `--out` and renamed into place only after it is complete (and
verified, when `--verifier` is given).
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import sslm_format as F  # noqa: E402

TOKENIZER_TYPES = (F.SectionType.TOKENIZER, F.SectionType.UNICODE_TABLES, F.SectionType.CHAT_TEMPLATE)
_NAMES = {F.SectionType.TOKENIZER: "TOKENIZER", F.SectionType.UNICODE_TABLES: "UNICODE_TABLES",
          F.SectionType.CHAT_TEMPLATE: "CHAT_TEMPLATE"}


class Refusal(Exception):
    pass


def _read_intact(path: Path, what: str) -> dict:
    if not path.is_file():
        raise Refusal(f"{what} {path} is not a file")
    try:
        header = F.read_header(str(path))
    except (ValueError, IndexError, OSError, struct.error) as exc:
        raise Refusal(f"{what} {path} is not a readable .sslm: {exc}") from exc
    if header["version"] != F.ARTIFACT_FORMAT_VERSION:
        raise Refusal(f"{what} {path} is artifact format version {header['version']}, "
                      f"not {F.ARTIFACT_FORMAT_VERSION}")
    try:
        F.check_intact(header)
    except ValueError as exc:
        raise Refusal(f"{what} {path}: {exc}") from exc
    return header


def _sections_of(header: dict, only=None) -> list:
    out = []
    for s in header["sections"]:
        if only is not None and s["type"] not in only:
            continue
        payload = bytes(header["data"][s["offset"]:s["offset"] + s["byte_size"]])
        out.append(F.Section(s["type"], payload, dtype=s["dtype"], elem_count=s["elem_count"],
                             alignment=s["alignment"]))
    return out


def combine(base: Path, tokenizer: Path, out: Path, verifier: Path | None = None, force: bool = False,
            origin: bool = True) -> str:
    """Writes the combined artifact at `out` and returns its integrity hash (hex). Raises Refusal.
    `origin` False (--no-origin) writes no base origin record and drops the base's."""
    out_resolved = out.resolve()
    if out_resolved in (base.resolve(), tokenizer.resolve()):
        raise Refusal("--out names one of the inputs")
    if out.exists() and not force:
        raise Refusal(f"{out} already exists (pass --force to replace it)")
    if not out_resolved.parent.is_dir():
        raise Refusal(f"the directory of {out} does not exist")
    if verifier is not None and not verifier.is_file():
        raise Refusal(f"the verifier {verifier} is not a file")
    base_h = _read_intact(base, "the base")
    tok_h = _read_intact(tokenizer, "the tokenizer artifact")
    base_types = [s["type"] for s in base_h["sections"]]
    have = [_NAMES[t] for t in TOKENIZER_TYPES if t in base_types]
    if have:
        raise Refusal(f"the base already carries {', '.join(have)}")
    tok_types = [s["type"] for s in tok_h["sections"]]
    missing = [_NAMES[t] for t in TOKENIZER_TYPES if t not in tok_types]
    if missing:
        raise Refusal(f"the tokenizer artifact has no {', '.join(missing)} section")
    doubled = [_NAMES[t] for t in TOKENIZER_TYPES if tok_types.count(t) > 1]
    if doubled:
        raise Refusal(f"the tokenizer artifact carries more than one {', '.join(doubled)} section")
    by_type = {s.type: s for s in _sections_of(tok_h, only=TOKENIZER_TYPES)}
    base_sections = _sections_of(base_h)
    sections = [s for s in base_sections if s.type != F.SectionType.BASE_ORIGIN] + [by_type[t] for t in TOKENIZER_TYPES]
    if origin:
        try:
            record = F.derived_base_origin(F.base_origin_payloads(base_h), base_h["integrity_hash"])
        except ValueError as exc:
            raise Refusal(f"the base origin record cannot be written: {exc}") from exc
        sections.append(F.Section(F.SectionType.BASE_ORIGIN, record))
    try:
        data, fingerprint = F.build_artifact(sections, flags=base_h["flags"])
    except (ValueError, KeyError, struct.error) as exc:
        raise Refusal(f"the inputs' sections cannot be written as one artifact: {exc!r}") from exc
    fd, tmp_name = tempfile.mkstemp(prefix=out.name + ".", suffix=".tmp", dir=str(out.parent))
    tmp = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        if verifier is not None:
            # sslm_verify <artifact> <manifest_out.json>: the manifest goes to a scratch file, removed after.
            manifest = tmp.with_suffix(".manifest.json")
            try:
                run = subprocess.run([str(verifier), str(tmp), str(manifest)], capture_output=True, text=True)
            finally:
                if manifest.exists():
                    manifest.unlink()
            if run.returncode != 0:
                tail = (run.stdout + run.stderr).strip().splitlines()[-1:] or [""]
                raise Refusal(f"the verifier rejected the combined artifact: {tail[0]}"
                              f"{F.old_verifier_hint(run.stdout + run.stderr)}")
        os.replace(tmp, out)
    finally:
        if tmp.exists():
            tmp.unlink()
    return fingerprint


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Attach a tokenizer artifact's sections to a model artifact.")
    ap.add_argument("--base", required=True, type=Path, help="the model .sslm (no tokenizer sections)")
    ap.add_argument("--tokenizer", required=True, type=Path, help="the tokenizer .sslm from the same checkpoint")
    ap.add_argument("--out", required=True, type=Path, help="the combined .sslm to write")
    ap.add_argument("--verifier", type=Path, default=None, help="sslm_verify, run on the output before it is kept")
    ap.add_argument("--force", action="store_true", help="replace an existing --out")
    ap.add_argument("--no-origin", action="store_true",
                    help="write no base origin record (and drop the base's): for a file that must load on an "
                         "engine before 1.20.0; adapters converted against the base then do not load on the output")
    args = ap.parse_args(argv)
    try:
        fingerprint = combine(args.base, args.tokenizer, args.out, args.verifier, args.force,
                              origin=not args.no_origin)
    except Refusal as exc:
        print(f"sslm_attach_tokenizer: REFUSED -- {exc}", file=sys.stderr)
        return 1
    print(f"sslm_attach_tokenizer: wrote {args.out} ({args.out.stat().st_size} bytes), integrity hash {fingerprint}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
