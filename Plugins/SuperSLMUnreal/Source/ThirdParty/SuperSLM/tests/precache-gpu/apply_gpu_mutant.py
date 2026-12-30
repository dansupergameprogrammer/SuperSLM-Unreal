"""The named mutants of the GPU prefix restore (precached-prefixes plan §7: 11.5's GPU leg, and the
upload and sharing-condition legs of 1.8 and 2.6).

usage: apply_gpu_mutant.py <path to src/gpu/gpu_1p0.cpp> <mutant>

Applies one mutant to the engine source in place, by exact single-occurrence replacement (it refuses when
the anchor text is missing or repeated). Build the cell that kills it with
tests/paged-kv-gpu/build_paged_kv_gpu_mingw.sh (or the .bat), run it, then restore the file with
`git checkout -- src/gpu/gpu_1p0.cpp`. Never commit a mutated tree.

One mutant, delta-j03, is not in gpu_1p0.cpp: it edits src/spx1_format.cpp (the reader the GPU restore calls),
found beside the given path as ../spx1_format.cpp. The tool prints every file it wrote; restore that one too
(`git checkout -- src/spx1_format.cpp`), and rebuild it into the engine the cell links.

  no-entry-guard   the restore without EntrySubmitGuard           -> pcg_cell_busy (3.4) goes red
  upload-skip      the restore writes the host mirror, no upload   -> pcg_cell_pool (1.8) goes red
  share-skip-f     the hint shared without the row comparison (f)  -> pcg_cell_pool (2.6/5.10) goes red
  freeze-set-removed the freeze-time setting removed (ac2fc2c7's normalisation in sslm_gpu_prefix_freezeImpl:
                   the snapshot and the bind permission left as the call history set them; plan §15.22,
                   rev 1.18.4)              -> pcg_cell_budget_snapshot (6.8) red on legs A, B and D;
                                               pcg_cell_restore_derived (8.16) red on its L = 0 twin
  bind-as-ready    restore's bind permission derived as for L > 0 (bind_eligible = false whatever L)
                                            -> pcg_cell_restore_derived (8.16) red on the L = 0 restore

Delta prefix saves on the GPU (1.20.0; plan superslm-prefix-delta-1p18 §13). Build target gd
(pcg_cell_delta, plain engine; pcg_cell_delta_faults, allocation-fault engine) and run both cells.
The six planted bugs of plan §13.6:
  delta-no-digest-check      the restore accepts any parent rows        -> pcg_cell_delta GD4, GD8, GD12
  delta-no-partial-copy      the parent's partial page is not copied    -> pcg_cell_delta GD1, GD3; faults GD10, GD14
  delta-never-share          a delta restore never shares               -> pcg_cell_delta GD1, GD3; faults GD10, GD14
  delta-digest-whole-length  save_delta hashes its own rows too         -> pcg_cell_delta GD1; faults (no restore)
  delta-skip-first-upload    the first drawn page is never uploaded     -> pcg_cell_delta GD3 (decode); faults GD14
  delta-unfrozen-parent      an unfrozen parent is accepted             -> pcg_cell_delta GD4
The coverage audit's survivors (GPU round 1; its mutant numbers), each killed by a leg added for it:
  delta-m01-parent-model-unchecked      the parent's model is not checked     -> pcg_cell_delta GD4 (another model handle)
  delta-m07-shared-pages-uploaded-too   the shared pages are uploaded again   -> pcg_cell_delta_faults GD14 (upload count)
  delta-m09-upload-failure-leak         an upload failure keeps its pages     -> pcg_cell_delta_faults GD10 (position 4)
  delta-m11-digest-cached-before-frozen-check   an open parent's digest kept  -> pcg_cell_delta GD11 (c)
  delta-m12b-shared-count-written-before-draw   a refusal reports shared pages -> pcg_cell_delta GD12; faults GD10
  delta-m14b-adapter-device-unchecked   the adapter device id is not checked  -> pcg_cell_delta GD8
  delta-m17-save-delta-refused-busy     save_delta takes the submit guard     -> pcg_cell_delta GD2 (Submitted)
  delta-m19-exhaustion-outranks-parent  free pages checked before the parent  -> pcg_cell_delta GD12 (the order leg)
  delta-m20-capacity-precheck-ignores-sharing   wants ceil(L/B) free pages    -> pcg_cell_delta GD12 (exact fit, zero draw)
  delta-m22-save-delta-other-context-accepted   save_delta of another context -> pcg_cell_delta GD2
  delta-m28-delta-scatter-single-chunk-per-page-pair   scatter not cut at every page -> pcg_cell_delta GD3 (40 -> 110)
  delta-m34-zero-draw-refused           a restore that draws nothing refused  -> pcg_cell_delta GD12 (zero draw); faults GD14
  delta-m36-save-delta-reads-the-parent-cache   save_delta uses the kept digest -> pcg_cell_delta GD11 (a)
  delta-m37-save-delta-fills-the-parent-cache   save_delta keeps its digest   -> pcg_cell_delta GD11 (b)
The coverage audit's survivors (GPU round 2; its mutant numbers), each killed by a leg added for it. n04 dies by
an access violation at a guard page (exit code 0xC0000005, the cell's last line a CRASH note naming the blob), not
by a failed check:
  delta-n03-scatter-wrong-after-third-boundary   scatter not cut after three cuts -> pcg_cell_delta GD3 (40 -> 110); faults GD14
  delta-n04-scatter-last-chunk-not-clamped-to-L  the last chunk copied page-whole -> pcg_cell_delta GD3 (guard page): crash
  delta-n05-parent-digest-compared-over-16-bytes half the parent digest compared  -> pcg_cell_delta GD8 (bytes 16 to 31)
  delta-n08b-delta-restore-takes-the-guard-after-the-parent-check   Busy out of order -> pcg_cell_delta GD4 (Busy)
  delta-n11-cross-pool-exact-fit-refused         cross pool wants a page to spare -> pcg_cell_delta GD12 (cross pool)
  delta-n14-begin-from-inherits-the-parent-digest-cache   begin_from copies the kept digest -> pcg_cell_delta GD11 (d)
  delta-n19-save-delta-scatter-last-chunk-not-clamped-to-L   save_delta's last chunk copied page-whole
                                                 -> both cells: crash (every save_delta writes at a guard page)
The coverage audit's survivors (GPU round 3; its mutant numbers), each killed by a leg added for it. j03 and j11
die by an access violation (exit code 0xC0000005, the cell's last line a CRASH note), not by a failed check:
  delta-j01-save-delta-size-slot-not-written-on-success   the size slot left as given -> pcg_cell_delta GD2 (a larger buffer)
  delta-j02-save-delta-sealed-over-the-callers-size       sealed over the buffer's size -> pcg_cell_delta GD2 (a larger buffer)
  delta-j03-readdelta-minimum-size-is-spx1s-184  (src/spx1_format.cpp) a short sealed delta read past its end
                                                 -> pcg_cell_delta GD8 (a 184-byte delta at a guard page): crash
  delta-j04-parent-copy-not-cut-after-the-second-boundary   the cross-pool copy not cut at every page
                                                 -> pcg_cell_delta GD5 (the grandchild onto a child in another pool)
  delta-j05-parent-copy-skipped-when-origin-under-one-page  -> pcg_cell_delta GD3 (origin 5)
  delta-j06-delta-restore-drops-the-schema-binding          -> pcg_cell_delta GD17
  delta-j10-empty-child-refused-across-pools                -> pcg_cell_delta GD5 (both empty children)
  delta-j11-delta-restore-writes-the-shared-slot-unchecked  -> pcg_cell_delta GD4 (no shared-pages slot): crash
  delta-j12-delta-restore-zeroes-the-k-channel-count        -> pcg_cell_delta GD1 (forged saturation counts)
The audits' other survivors are equivalent or need a seam that does not exist; pcg_cell_delta.cpp's header lists them.
"""
import os
import sys

GUARD = """	// 2. EntrySubmitGuard (§4.4): the pool upload reaches the singleton; scope any sequence; after the
	// argument refusals, before the blob is read.
	if (const SslmGpuStatus g = EntrySubmitGuard(GuardScope::kAny, GuardDevice::kReachesSingleton); g != SSLM_OK) {
		return g;
	}
	// 3-10. The blob, through the SPX1 reader,"""

UPLOAD = """	try {
#if defined(SUPERSLM_GPU_ALLOC_FAULT_INJECTION)
		g_gpu_prefix_restore_fault.upload_regions = static_cast<uint32_t>(regions.size());
		if (FireGpuPrefixRestoreFault(4, kv)) throw std::bad_alloc();
#endif
		superslm_gpu::UploadPoolRegionsSync(dev, pool, regions);
	} catch (...) {
		const SslmGpuStatus fault = ClassifyHandleFault(&dev);
		superslm::kv_pages::HolderRelease(kv);
		return fault;
	}
	// The prefix as saved:"""

SHARE_F = """	if (share) {  // (f)
		const size_t span_bytes = static_cast<size_t>(B) * D;
		for (size_t r = 0; share && r < runs; ++r) {
			const uint8_t* run_src = rows + r * static_cast<size_t>(L) * D;"""

FREEZE_SET = """	SslmGpuSequenceHandle* seq = prefix->seq;
	const bool ready = seq->context_length > 0 && seq->ready_for_logits;  // restore: ready = L > 0 (a savable prefix)
	seq->prefill_hidden_codes = seq->hidden_codes;
	seq->prefill_hidden_valid = ready;
	seq->bind_eligible = seq->context_length == 0;                      // restore: bind_eligible = !(L > 0)
	return SSLM_OK;"""

RESTORE_BIND = """	h->prefill_hidden_valid = ready;
	h->bind_eligible = !ready;"""

# ---- delta prefix saves (1.20.0) ----
D_DIGEST = "		if (GpuPrefixRowsDigest(parent) != d.parent_rows_digest) return SSLM_RESTORE_PARENT_MISMATCH;\n"
D_PARTIAL = "				    for (int64_t p0 = first_private; p0 < dO;) {\n"
D_SHARE = "		const uint32_t ds = parent_pool == pool ? static_cast<uint32_t>(dO / dB) : 0u;\n"
D_HASH = "	HashMirrorRows(pool, seq->holder, runs, D, origin, parent_digest);\n"
D_REGLOOP = "	for (uint32_t i = s; i < needed; ++i) {\n		regions.push_back("
D_PARENT = """		if (parent == nullptr || !parent->frozen || parent->ctx != ctx || parent->model != model ||
		    parent->pool == nullptr || parent->seq == nullptr || parent->seq->holder == nullptr ||
		    parent->seq->context_length != dO ||"""
D_PARENT_DECL = "		SslmGpuPrefixHandle* parent = parent_or_null;\n"
D_PPOOL = "		const SslmGpuKvPoolHandle* parent_pool = parent->pool;\n"
D_CALL = """		return GpuRestorePrefixPages(
		    ctx, model, pool, d.header, d.schema_index, d.residual, psrc, ds,"""
D_READ = "		switch (superslm::spx1::ReadDelta(static_cast<const uint8_t*>(blob), n, expect, &d)) {"
D_UPLOAD_CATCH = """		const SslmGpuStatus fault = ClassifyHandleFault(&dev);
		superslm::kv_pages::HolderRelease(kv);
		return fault;
	}
	// The prefix as saved:"""
D_SAVE_HEAD = """	if (!ctx || !prefix || prefix->ctx != ctx || prefix->seq == nullptr) return SSLM_SEQUENCE_KV_BUFFER_MISMATCH;
	if (!prefix->frozen) return SSLM_GPU_PREFIX_REJECTED;
	const SslmGpuSequenceHandle* seq = prefix->seq;
	const SslmGpuModelHandle* model = prefix->model;
	const SslmGpuKvPoolHandle* pool = prefix->pool;
	const superslm::SequenceLayerState& st = seq->live_state;
	const int64_t L = st.context_length;
	const int64_t origin = seq->origin;"""
D_SCATTER = "					    const int64_t c = std::min<int64_t>(dL - p0, dB - p0 % dB);"
D_FREECHK = """		{ uint32_t mf = 0, msh = 0; superslm::kv_pages::PoolCounts(pool->pages, &mf, &msh);
		  if (mf < superslm_gpu::kv_pool::PagesToCover(dL, dB)) return SSLM_GPU_KV_POOL_EXHAUSTED; }  // MUTANT
"""
D_M14B = """		struct MutB { SslmGpuContext* c; const uint8_t* b; size_t n; } mutb{ctx, static_cast<const uint8_t*>(blob), n};
		expect.adapter_user = &mutb;
		expect.adapter_ids = +[](void* u, uint32_t* v, uint32_t* dv) -> bool {
			MutB* m = static_cast<MutB*>(u);
			if (!ContextAdapterIds(m->c, v, dv)) return false;
			if (m->n >= 28) std::memcpy(dv, m->b + 24, 4);
			return true;
		};  // MUTANT delta-m14b
"""
D_BEGIN_FROM = """	const SslmGpuStatus st = MakePooledSeqUnpublished(ctx, model, pool, budget, &h);
	if (st != SSLM_OK) return st;
	superslm_gpu::harness::Device& dev = superslm_gpu::harness::GetDevice();
	std::vector<superslm_gpu::PoolUploadRegion> regions;
	Microsoft::WRL::ComPtr<ID3D12Resource> staging;
"""
D_SAVE_TAIL = """			p0 += n;
		}
	}
	superslm::spx1::Seal(p, required);
	*out_blob_size = required;
	return SSLM_OK;
"""
D_SAVE_CHUNK = """			const int64_t n = std::min<int64_t>(L - p0, B - p0 % B);
			std::memcpy(run_dst + static_cast<size_t>(p0 - origin) * D"""
D_PCOPY = "					    const int64_t c = std::min({dO - p0, dB - p0 % dB, pB - p0 % pB});"
D_READ_IDENTITY = "CheckIdentity(p, n, kDeltaHeaderBytes, kDeltaMagic, x, &id)"
SPX1_FORMAT = "../spx1_format.cpp"  # beside src/gpu: an entry's third element names its file, relative to gpu_1p0.cpp
D_N08B_GUARD = "	if (const SslmGpuStatus g = EntrySubmitGuard(GuardScope::kAny, GuardDevice::kReachesSingleton); g != SSLM_OK) {"

M = {
    "delta-no-digest-check": [(D_DIGEST, "		(void)GpuPrefixRowsDigest(parent);  // MUTANT delta-no-digest-check\n")],
    "delta-no-partial-copy": [(D_PARTIAL, "				    for (int64_t p0 = dO; p0 < dO;) {  // MUTANT delta-no-partial-copy\n")],
    "delta-never-share": [(D_SHARE, "		const uint32_t ds = 0u;  // MUTANT delta-never-share\n")],
    "delta-digest-whole-length": [(D_HASH, "	HashMirrorRows(pool, seq->holder, runs, D, L, parent_digest);  // MUTANT delta-digest-whole-length\n")],
    "delta-skip-first-upload": [(D_REGLOOP, "	for (uint32_t i = s + 1; i < needed; ++i) {  // MUTANT delta-skip-first-upload\n		regions.push_back(")],
    "delta-unfrozen-parent": [(D_PARENT, D_PARENT.replace("!parent->frozen || ", "/* MUTANT delta-unfrozen-parent */ "))],
    "delta-m01-parent-model-unchecked": [(D_PARENT, D_PARENT.replace(" || parent->model != model", " /* MUTANT delta-m01 */"))],
    "delta-m07-shared-pages-uploaded-too": [(D_REGLOOP, "	for (uint32_t i = 0; i < needed; ++i) {  // MUTANT delta-m07\n		regions.push_back(")],
    "delta-m09-upload-failure-leak": [(D_UPLOAD_CATCH, D_UPLOAD_CATCH.replace("		superslm::kv_pages::HolderRelease(kv);\n", "		// MUTANT delta-m09\n"))],
    "delta-m11-digest-cached-before-frozen-check": [(D_PARENT, """		if (parent != nullptr && parent->pool != nullptr && parent->seq != nullptr && parent->seq->holder != nullptr &&
		    parent->ctx == ctx && parent->model == model) (void)GpuPrefixRowsDigest(parent);  // MUTANT delta-m11
""" + D_PARENT)],
    "delta-m12b-shared-count-written-before-draw": [(D_CALL, "		if (out_shared_pages) *out_shared_pages = ds;  // MUTANT delta-m12b\n" + D_CALL)],
    "delta-m14b-adapter-device-unchecked": [(D_READ, D_M14B + D_READ)],
    "delta-m17-save-delta-refused-busy": [(D_SAVE_HEAD, D_SAVE_HEAD.replace("	if (!prefix->frozen)", "	if (const SslmGpuStatus g = EntrySubmitGuard(GuardScope::kAny, GuardDevice::kReachesSingleton); g != SSLM_OK) return g;  // MUTANT delta-m17\n	if (!prefix->frozen)"))],
    "delta-m19-exhaustion-outranks-parent": [(D_PARENT_DECL, D_FREECHK + D_PARENT_DECL)],
    "delta-m20-capacity-precheck-ignores-sharing": [(D_PPOOL, D_FREECHK + D_PPOOL)],
    "delta-m22-save-delta-other-context-accepted": [(D_SAVE_HEAD, D_SAVE_HEAD.replace("prefix->ctx != ctx || ", "/* MUTANT delta-m22 */ "))],
    "delta-m28-delta-scatter-single-chunk-per-page-pair": [(D_SCATTER, "					    const int64_t c = std::min<int64_t>(dL - p0, (p0 == dO ? dB - p0 % dB : 2 * dB));  // MUTANT delta-m28")],
    "delta-m34-zero-draw-refused": [(D_CALL, "		if (ds >= superslm_gpu::kv_pool::PagesToCover(dL, dB)) return SSLM_SEQUENCE_KV_BUFFER_MISMATCH;  // MUTANT delta-m34\n" + D_CALL)],
    "delta-m36-save-delta-reads-the-parent-cache": [(D_HASH, "	if (prefix->rows_digest_ready) std::memcpy(parent_digest, prefix->rows_digest.data(), 32);  // MUTANT delta-m36\n	else HashMirrorRows(pool, seq->holder, runs, D, origin, parent_digest);\n")],
    "delta-m37-save-delta-fills-the-parent-cache": [(D_HASH, D_HASH + "	{ SslmGpuPrefixHandle* mp = const_cast<SslmGpuPrefixHandle*>(prefix); std::memcpy(mp->rows_digest.data(), parent_digest, 32); mp->rows_digest_ready = true; }  // MUTANT delta-m37\n")],
    "delta-n03-scatter-wrong-after-third-boundary": [(D_SCATTER, "					    const int64_t c = std::min<int64_t>(dL - p0, (p0 < (dO / dB + 3) * dB ? dB - p0 % dB : 2 * dB));  // MUTANT delta-n03")],
    "delta-n04-scatter-last-chunk-not-clamped-to-L": [(D_SCATTER, "					    const int64_t c = dB - p0 % dB;  // MUTANT delta-n04")],
    "delta-n05-parent-digest-compared-over-16-bytes": [(D_DIGEST, """		{ const std::array<uint8_t, 32> mpd = GpuPrefixRowsDigest(parent);  // MUTANT delta-n05
		  if (std::memcmp(mpd.data(), d.parent_rows_digest.data(), 16) != 0) return SSLM_RESTORE_PARENT_MISMATCH; }
""")],
    "delta-n08b-delta-restore-takes-the-guard-after-the-parent-check": [
        (GUARD, GUARD.replace(D_N08B_GUARD, "	if (superslm::spx1::IsDelta(static_cast<const uint8_t*>(blob), n)) {  // MUTANT delta-n08b\n	} else " + D_N08B_GUARD.lstrip())),
        (D_PPOOL, "		if (const SslmGpuStatus mg = EntrySubmitGuard(GuardScope::kAny, GuardDevice::kReachesSingleton); mg != SSLM_OK) return mg;  // MUTANT delta-n08b\n" + D_PPOOL)],
    "delta-n11-cross-pool-exact-fit-refused": [(D_PPOOL, D_PPOOL + """		{ uint32_t mf = 0, msh = 0; superslm::kv_pages::PoolCounts(pool->pages, &mf, &msh);
		  if (parent_pool != pool && mf <= superslm_gpu::kv_pool::PagesToCover(dL, dB)) return SSLM_GPU_KV_POOL_EXHAUSTED; }  // MUTANT delta-n11
""")],
    "delta-n14-begin-from-inherits-the-parent-digest-cache": [(D_BEGIN_FROM, D_BEGIN_FROM + "	{ std::lock_guard<std::mutex> mlk(parent->rows_digest_mu); p->rows_digest = parent->rows_digest; p->rows_digest_ready = parent->rows_digest_ready; }  // MUTANT delta-n14\n")],
    "delta-n19-save-delta-scatter-last-chunk-not-clamped-to-L": [(D_SAVE_CHUNK, D_SAVE_CHUNK.replace("std::min<int64_t>(L - p0, B - p0 % B);", "B - p0 % B;  // MUTANT delta-n19"))],
    "delta-j01-save-delta-size-slot-not-written-on-success": [(D_SAVE_TAIL, D_SAVE_TAIL.replace("	*out_blob_size = required;\n", "	// MUTANT delta-j01\n"))],
    "delta-j02-save-delta-sealed-over-the-callers-size": [(D_SAVE_TAIL, D_SAVE_TAIL.replace("Seal(p, required);", "Seal(p, *out_blob_size);  // MUTANT delta-j02"))],
    "delta-j03-readdelta-minimum-size-is-spx1s-184": [(D_READ_IDENTITY, "CheckIdentity(p, n, kHeaderBytes /* MUTANT delta-j03 */, kDeltaMagic, x, &id)", SPX1_FORMAT)],
    "delta-j04-parent-copy-not-cut-after-the-second-boundary": [(D_PCOPY, "					    (void)pB; const int64_t c = std::min<int64_t>(dO - p0, (p0 < 2 * dB ? dB - p0 % dB : 2 * dB));  // MUTANT delta-j04")],
    "delta-j05-parent-copy-skipped-when-origin-under-one-page": [(D_PARTIAL, "				    for (int64_t p0 = first_private; p0 < dO && dO >= dB;) {  // MUTANT delta-j05\n")],
    "delta-j06-delta-restore-drops-the-schema-binding": [(D_CALL, D_CALL.replace("d.schema_index", "-1 /* MUTANT delta-j06 */"))],
    "delta-j10-empty-child-refused-across-pools": [(D_CALL, "		if (parent_pool != pool && dL == dO) return SSLM_RESTORE_PARENT_MISMATCH;  // MUTANT delta-j10\n" + D_CALL)],
    "delta-j11-delta-restore-writes-the-shared-slot-unchecked": [(D_CALL, "		*out_shared_pages = 0;  // MUTANT delta-j11: no null test\n" + D_CALL)],
    "delta-j12-delta-restore-zeroes-the-k-channel-count": [(D_CALL, "		d.header.k_channel_landing_saturation_count = 0;  // MUTANT delta-j12\n" + D_CALL)],
    "no-entry-guard": [(GUARD, "\t// MUTANT no-entry-guard\n\t// 3-10. The blob, through the SPX1 reader,")],
    "upload-skip": [(UPLOAD, "\t(void)dev;  // MUTANT upload-skip\n\t// The prefix as saved:")],
    "share-skip-f": [(SHARE_F, SHARE_F.replace("if (share) {  // (f)", "if (false) {  // MUTANT share-skip-f"))],
    "freeze-set-removed": [(FREEZE_SET, "\t// MUTANT freeze-set-removed\n\treturn SSLM_OK;")],
    "bind-as-ready": [(RESTORE_BIND, "\th->prefill_hidden_valid = ready;\n\th->bind_eligible = false;  // MUTANT bind-as-ready")],
}


def main() -> int:
    if len(sys.argv) != 3 or sys.argv[2] not in M:
        print(__doc__)
        return 2
    path, name = sys.argv[1], sys.argv[2]
    texts = {}  # file -> its mutated text; nothing is written unless every anchor of the mutant was found once
    for old, new, *other in M[name]:
        target = os.path.normpath(os.path.join(os.path.dirname(path), other[0])) if other else path
        if target not in texts:
            texts[target] = open(target, encoding="utf-8").read()
        n = texts[target].count(old)
        if n != 1:
            print(f"apply_gpu_mutant: {name}: anchor found {n} times (want 1) in {target}")
            return 1
        texts[target] = texts[target].replace(old, new)
    for target, src in texts.items():
        open(target, "w", encoding="utf-8").write(src)
        print(f"apply_gpu_mutant: {name} applied to {target}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
