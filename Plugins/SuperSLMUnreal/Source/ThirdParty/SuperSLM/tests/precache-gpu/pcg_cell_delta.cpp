// SuperSLM 1.20.0 delta prefix saves on the GPU (plan superslm-prefix-delta-1p18 rev 3, §13.2 and §13.3; step S5):
// sslm_gpu_prefix_save_delta, and sslm_gpu_prefix_restore of an 'SPD1' delta onto its required parent. The GPU
// twins of the CPU's E6 cells (tests/precache/e6_delta.cpp), on pkv_def (B = 16, cap 4096):
//   GD1  the delta's bytes: built here from the same prefix's full 'SPX1' save (ExpectedDelta), so the engine's
//        writer is not reused; the two-call sizing writes nothing past the size; a child restored from its delta,
//        and one restored privately from its full save, save the same delta (§4.1); and the header's state
//        comes through a restore: five distinct saturation counts forged into a delta and re-sealed are the
//        counts the restored prefix saves (the CPU's D7 leg; one of the fixture's own counts is zero);
//   GD2  the save's refusals: null arguments, an unfrozen prefix, a root prefix (origin 0), a short buffer, a
//        prefix of another context (the size slot untouched); a buffer larger than the size (the slot is set to
//        the size, the bytes are the delta, the tail is untouched); and it is never Busy: beside a Submitted
//        sequence it is OK with the same bytes;
//   GD3  restore onto the parent in its pool: floor(origin/B) pages shared, ceil(L/B) - s drawn, the restored
//        prefix's full save equals the saved prefix's, its table's leading entries are the parent's, and its
//        adopter decodes the saved prefix's adopter's tokens (so the device holds the rows, not only the mirror);
//        a child whose own rows cross four page boundaries and end on a partial page (40 -> 110: five cuts); the
//        parent kinds that are not restores: a prefill-built parent, and the original begin_from child as the
//        grandchild's parent; and the guard-page leg: each kind of blob (the long child's delta, the
//        grandchild's, an empty child's, an 'SPX1') restored from a copy that ends on the last byte of a
//        committed page with a no-access page after it, so a restore that reads one byte past the blob dies
//        there, and the saves written into buffers placed the same way (as every save_delta of this cell is);
//        origins under one page and of exactly one page (5 and B: nothing and one page shared, the parent's rows
//        copied or not at all); and blobs and buffers at odd addresses (no reader or writer assumes alignment);
//   GD4  the parent is required: null, not frozen, another length, the same length with other rows, a parent of
//        another model handle (the same file loaded twice, the same rows) and of another context -> the new
//        status, the out-handle null, nothing drawn; a malformed delta with no parent is the reader's refusal;
//        and Busy's place in the order (gpu_1p0.h: after the argument refusals, before the blob is read):
//        beside a Submitted sequence a delta with its parent, with no parent, with a wrong parent and with a bad
//        digest are each SSLM_BUSY with nothing drawn, and after the drain the delta restores; and a restore
//        given no shared-pages slot (a null out_shared_pages), for a refusal and for a success;
//   GD5  a parent in another pool of the model is a row source: s = 0, ceil(L/B) drawn, the same bytes and tokens;
//        for the child (40 parent rows copied), the grandchild onto a child in the other pool (origin 64: four
//        full parent pages copied), and both empty children (every row from the parent);
//   GD6  the backend: a GPU delta edited to backend 0, a real CPU delta, and a GPU delta given to the CPU restore;
//   GD7  sslm_prefix_assemble on a real GPU parent 'SPX1' and a real GPU 'SPD1' gives the child's full save;
//   GD8  the reader's verdicts on a delta (the adapter's vendor and its device id each edited alone among
//        them), each with the true parent given and nothing drawn; the parent rows digest is compared whole:
//        each of its 32 bytes edited in turn is the parent refusal; and short deltas at a guard page: the delta
//        cut to 184, 200, 216 and 231 bytes and re-sealed (so its digest is right for its size and the reader
//        goes on to its fields), and its first 1, 3, 4 and 27 bytes, each the reader's refusal;
//   GD9  a chain in a fresh pool: the parent from its 'SPX1', the child from its delta, the grandchild from its
//        delta onto the restored child (a page-aligned origin: no row is copied from the parent);
//   GD11 the rows digest cache's sequential legs (the CPU D11's; one handle has two digests, over [0, origin) for
//        its own delta and over its whole length as a parent): save_delta of a child already used as a parent;
//        a grandchild restored onto a child whose delta was saved first; a parent offered while still open
//        and one token short (refused), then finished and frozen, which must then be accepted; and a child begun
//        and frozen from a parent whose digest is already kept, then used as a parent itself (begin_from
//        carries nothing of the parent's cache);
//   GD12 real exhaustion, no seam: a pool one page short (SSLM_GPU_KV_POOL_EXHAUSTED, nothing drawn, 0 shared
//        reported); an exact fit (OK, 0 pages left); a wrong parent in a pool one page short (the parent refusal
//        outranks exhaustion); a zero-draw restore (an empty child at a page-aligned origin: every page shared);
//        and the parent in another pool (nothing shared, ceil(L/B) drawn): an exact fit, and one page short
//        with nothing drawn in either pool;
//   GD13 an empty child (L == origin): a delta with no rows, restored by copying the parent's partial page;
//   GD16 the parent released after the restore: the restored prefix still saves the child's bytes and decodes
//        its tokens, and once it is released too the pool is whole;
//   GD17 a schema-bound parent and child (the CPU D12's twin; pkv_def carries one schema): the child's save
//        names the schema, its delta is the bytes its full save implies, the delta restored onto the restored
//        bound parent saves the child's bytes (binding and walk state included), decodes its adopter's tokens
//        and saves the same delta again. (GD10 and GD14 are pcg_cell_delta_faults'; there is no GD15.)
// Every refusal is graded by Refused (pcg_helpers.h): the status, a null out-handle and 0 shared pages reported.
// The cell cannot lose legs silently: its last check is that it reached kCheckFloor checks (below).
// The CPU's 8-thread cell (D11) has no GPU twin: sslm_gpu_prefix_restore submits the pool upload and must be
// externally serialized (gpu_1p0.h, "Thread-safety"), so concurrent restores are not a supported use. D11's
// single-thread legs are GD11.
//
// Page counts are read with sslm_gpu_kv_pool_stats (free pages, under the pool's mutex), before and after. That
// the upload covers exactly the drawn pages is counted in pcg_cell_delta_faults (GD14, a test-build seam).
//
// Each cell prints the adapter it ran on at its start (description, vendor id, device id), read through DXGI
// the way the harness selects it. It is printed only: no check reads it, and no count depends on it.
//
// KNOWN UNCOVERED (coverage audit, GPU rounds 1 to 3; the mutant names are the audit's, and the killable ones
// are named mutants of apply_gpu_mutant.py):
//   - save_delta's rest rule (m23): no public verb leaves a frozen prefix off a token boundary, and the GPU has no
//     seam like the CPU's sslm_pc_test_only_set_prefix_layer, so the state cannot be reached.
//   - kAdapterUnavailable -> SSLM_DEVICE_LOST (m18b): needs an adapter whose GetDesc1 fails; no seam, as for 'SPX1'.
//   - Equivalent mutants, which no leg can tell from the build: the parent's context check alone (m02: implied
//     by the model check; GD4's other-context parent fails both); the parent's length test as < (m03: the digest
//     is over the handle's whole length); save_delta's own origin < 1 test (m15: spx1::DeltaSize refuses origin
//     0 too); the source-pool page cut (m24: one B per model on the GPU); the parent's mapped-pages guard (m25:
//     defensive); the digest cache's mutex (m10) and its ready flag (m38): restores are serialized by contract
//     and a recomputed digest is the same digest; an empty sharing child's one drawn page left off the upload
//     (round 2's n12: the page is partial, and an adopter copies a partial tail page from the mirror).
//   - A digest cache that outlives its handle (round 2's n06, keyed by address) is caught only when the allocator
//     reuses an address (GD4, GD9, GD11 (c)); the audit found no deterministic leg.
//   - The residue round 3 recorded as acceptable: a real upload failure (the faults cell's position 4 is a
//     std::bad_alloc thrown in the upload's place) and device loss; concurrent restores (unsupported by
//     contract, above); a length near the context cap (4096: every length here is 110 or less, so the size
//     arithmetic and the cap refusal are not graded at scale); a read or write before a buffer's start (only a
//     buffer's end is at a guard page); and anything adapter-specific in the upload beyond what the decode legs
//     see on each adapter they are run on.
//
// RED AT S5: sslm_gpu_prefix_save_delta is a stub returning SSLM_DEVICE_LOST, so no cell has a delta to grade.
//
// Run: pcg_cell_delta.exe --fixture-dir=DIR (pkv_def).
#include "pcg_helpers.h"
#include "g1e_cpu_twin.h"

#include <cstdio>

using namespace pcg;

namespace {

constexpr GS kParentMismatch = static_cast<GS>(34);
static_assert(kParentMismatch == GS::SSLM_RESTORE_PARENT_MISMATCH, "plan §13.2: appended last, ordinal 34");
constexpr GS KV = GS::SSLM_SEQUENCE_KV_BUFFER_MISMATCH;

// The `checks=` total this cell prints when every leg runs (pkv_def; it depends on the fixture and on nothing of
// the adapter). main's last check is that the cell reached it, so a leg that stops running turns the cell red.
// Raise it to the new total whenever a leg or a check is added; lower it only with the leg it paid for.
constexpr int kCheckFloor = 660;

constexpr size_t kDeltaHeader = 232;
constexpr size_t kOffParentDigest = 184, kOffRuns = 216, kOffHeadDim = 220, kOffHidden = 224, kOffReserved = 228;

size_t Runs(const Geo& g) { return size_t{g.L} * 2u * g.Hkv; }

uint32_t FreePages(const Rig& rig) {
	SslmGpuKvPoolStats s{};
	s.struct_size = sizeof(s);
	const GS st = sslm_gpu_kv_pool_stats(rig.pool, &s);
	CHECK_MSG(st == GS::SSLM_OK, "sslm_gpu_kv_pool_stats: %s", Name(st));
	return s.free_pages;
}

// The SPD1 a frozen nested prefix must save, from its full SPX1 save: SPX1's 184 header bytes under the magic
// 'SPD1', the SHA-256 of rows [0, origin) of every run in SPX1's order, the geometry, the residual, then rows
// [origin, L) of every run; the digest at 28 over the whole blob with that field zeroed.
std::vector<uint8_t> ExpectedDelta(const std::vector<uint8_t>& full, const Geo& g) {
	const Spx1 v = Spx1Parse(full, g);
	if (!v.magic || !v.size_exact || v.origin < 1 || v.origin > v.length) return {};
	const size_t L = static_cast<size_t>(v.length), O = static_cast<size_t>(v.origin), D = g.D, runs = Runs(g);
	const uint8_t* rows = full.data() + kHeader + g.hidden;
	std::vector<uint8_t> parent_rows;
	parent_rows.reserve(runs * O * D);
	for (size_t r = 0; r < runs; ++r) parent_rows.insert(parent_rows.end(), rows + r * L * D, rows + r * L * D + O * D);
	std::vector<uint8_t> d(kDeltaHeader + g.hidden + runs * (L - O) * D, 0);
	std::memcpy(d.data(), full.data(), kHeader);
	std::memcpy(d.data(), "SPD1", 4);
	superslm::Sha256Hash(parent_rows.data(), parent_rows.size(), d.data() + kOffParentDigest);
	Put32(d, kOffRuns, static_cast<uint32_t>(runs));
	Put32(d, kOffHeadDim, g.D);
	Put32(d, kOffHidden, static_cast<uint32_t>(g.hidden));
	Put32(d, kOffReserved, 0);
	std::memcpy(d.data() + kDeltaHeader, full.data() + kHeader, g.hidden);
	uint8_t* out = d.data() + kDeltaHeader + g.hidden;
	for (size_t r = 0; r < runs; ++r) {
		std::memcpy(out + r * (L - O) * D, rows + r * L * D + O * D, (L - O) * D);
	}
	Redigest(d);
	return d;
}

// Every save_delta of this cell writes into a buffer of exactly the queried size that ends at a guard page
// (GuardedBytes): a byte written past the size is an access violation at the write, named by the crash note.
std::vector<uint8_t> SaveDelta(const Env& e, const SslmGpuPrefixHandle* p, GS* status = nullptr) {
	size_t need = 0;
	const GS q = sslm_gpu_prefix_save_delta(e.ctx, p, nullptr, &need);
	std::vector<uint8_t> blob;
	GS st = q;
	if (q == GS::SSLM_OUTPUT_BUFFER_TOO_SMALL && need >= kDeltaHeader) {
		GuardedBytes g(need, 0xA5);
		size_t n = need;
		if (g.p) {
			const CrashNote note("sslm_gpu_prefix_save_delta into a " + std::to_string(need) +
			                     "-byte buffer ending at a guard page");
			st = sslm_gpu_prefix_save_delta(e.ctx, p, g.p, &n);
		} else {
			st = GS::SSLM_DEVICE_LOST;
		}
		CHECK_MSG(g.p && (st != GS::SSLM_OK || n == need), "sslm_gpu_prefix_save_delta wrote %zu bytes of %zu (guarded buffer %s)",
		          n, need, g.p ? "ok" : "not allocated");
		blob = g.Bytes();
	}
	if (status) {
		*status = st;
	} else {
		CHECK_MSG(st == GS::SSLM_OK, "sslm_gpu_prefix_save_delta: size query %s (size %zu), save %s", Name(q), need,
		          Name(st));
	}
	if (st != GS::SSLM_OK) blob.clear();
	return blob;
}

// A child of the frozen `parent`: begin_from, `ext` tokens, frozen unless `freeze` is false.
SslmGpuPrefixHandle* Child(Rig& rig, SslmGpuPrefixHandle* parent, const std::vector<int32_t>& ext, bool freeze = true) {
	SslmGpuPrefixHandle* k = nullptr;
	GS st = sslm_gpu_prefix_begin_from(rig.ctx, parent, ext.empty() ? 1 : static_cast<int32_t>(ext.size()), &k);
	if (st == GS::SSLM_OK && !ext.empty()) st = PrefixPrefillAll(rig.ctx, k, ext, 0, rig.e.full_budget);
	if (st == GS::SSLM_OK && freeze) st = sslm_gpu_prefix_freeze(rig.ctx, k);
	CHECK_MSG(st == GS::SSLM_OK, "a child of %zu tokens: %s", ext.size(), Name(st));
	if (st != GS::SSLM_OK) {
		if (Real(k)) sslm_gpu_prefix_release(rig.ctx, k);
		return nullptr;
	}
	return rig.Prefix(k);
}

// The saves every cell reads: a parent of 40 tokens (3 pages, 2 full), a child of 24 more (L = 64, origin 40, not
// page aligned), a grandchild of 20 more (L = 84, origin 64, page aligned), an empty child of the parent, a long
// child of the parent (70 more: L = 110, so its own rows cross the page boundaries at 48, 64, 80 and 96 and end
// 14 rows into its last page: five cuts, the fifth a partial page), and an empty child of the child (L = origin =
// 64, page aligned: it owns no page).
struct World {
	std::vector<int32_t> pt = PrefixTokens(40, 3), ct = PrefixTokens(24, 5), gt = PrefixTokens(20, 6);
	std::vector<int32_t> lt = PrefixTokens(70, 7);
	std::vector<uint8_t> parent_full, child_full, child_delta, grand_full, grand_delta, empty_full, empty_delta;
	std::vector<uint8_t> long_full, long_delta, empty2_full, empty2_delta;
	std::vector<int32_t> child_tokens, grand_tokens, long_tokens;  // 12 greedy tokens of an adopter of each
	bool ok = false;
};

constexpr int64_t kParentLen = 40, kChildLen = 64, kGrandLen = 84, kLongLen = 110, kDecode = 12;

// Releases a prefix the rig tracks, now.
void Drop(Rig& rig, SslmGpuPrefixHandle* p) {
	for (auto it = rig.prefixes.begin(); it != rig.prefixes.end(); ++it) {
		if (*it == p) {
			rig.prefixes.erase(it);
			break;
		}
	}
	CHECK(sslm_gpu_prefix_release(rig.ctx, p) == GS::SSLM_OK);
}

World Build(const Env& e) {
	World w;
	Rig rig(e, 48);
	if (!rig.pool) return w;
	SslmGpuPrefixHandle* parent = Prefix(rig, w.pt);
	SslmGpuPrefixHandle* child = parent ? Child(rig, parent, w.ct) : nullptr;
	SslmGpuPrefixHandle* grand = child ? Child(rig, child, w.gt) : nullptr;
	SslmGpuPrefixHandle* empty = parent ? Child(rig, parent, {}) : nullptr;
	SslmGpuPrefixHandle* longc = parent ? Child(rig, parent, w.lt) : nullptr;
	SslmGpuPrefixHandle* empty2 = child ? Child(rig, child, {}) : nullptr;
	if (!parent || !child || !grand || !empty || !longc || !empty2) return w;
	w.parent_full = SavePrefix(e, parent);
	w.child_full = SavePrefix(e, child);
	w.grand_full = SavePrefix(e, grand);
	w.empty_full = SavePrefix(e, empty);
	w.long_full = SavePrefix(e, longc);
	w.empty2_full = SavePrefix(e, empty2);
	w.child_delta = SaveDelta(e, child);
	w.grand_delta = SaveDelta(e, grand);
	w.empty_delta = SaveDelta(e, empty);
	w.long_delta = SaveDelta(e, longc);
	w.empty2_delta = SaveDelta(e, empty2);
	w.child_tokens = AdopterTokens(rig, child, kChildLen, kDecode, w.ct.back());
	w.grand_tokens = AdopterTokens(rig, grand, kGrandLen, kDecode, w.gt.back());
	w.long_tokens = AdopterTokens(rig, longc, kLongLen, kDecode, w.lt.back());
	w.ok = !w.parent_full.empty() && !w.child_full.empty() && !w.grand_full.empty() && !w.empty_full.empty() &&
	       !w.long_full.empty() && !w.empty2_full.empty() && !w.child_delta.empty() && !w.grand_delta.empty() &&
	       !w.empty_delta.empty() && !w.long_delta.empty() && !w.empty2_delta.empty() &&
	       w.child_tokens.size() == static_cast<size_t>(kDecode) && w.grand_tokens.size() == static_cast<size_t>(kDecode) &&
	       w.long_tokens.size() == static_cast<size_t>(kDecode);
	CHECK_MSG(w.ok,
	          "the cells' saves: parent %zu, child %zu / delta %zu, grandchild %zu / delta %zu, empty %zu / delta %zu, "
	          "long child %zu / delta %zu, empty child of the child %zu / delta %zu",
	          w.parent_full.size(), w.child_full.size(), w.child_delta.size(), w.grand_full.size(), w.grand_delta.size(),
	          w.empty_full.size(), w.empty_delta.size(), w.long_full.size(), w.long_delta.size(), w.empty2_full.size(),
	          w.empty2_delta.size());
	return w;
}

// ---- GD1: the bytes ------------------------------------------------------------------------------------------------

void Gd1(const Env& e, const World& w) {
	const struct {
		const char* what;
		const std::vector<uint8_t>* full;
		const std::vector<uint8_t>* delta;
		int64_t L, O;
	} legs[] = {{"child", &w.child_full, &w.child_delta, kChildLen, kParentLen},
	            {"grandchild", &w.grand_full, &w.grand_delta, kGrandLen, kChildLen},
	            {"empty child", &w.empty_full, &w.empty_delta, kParentLen, kParentLen},
	            {"long child", &w.long_full, &w.long_delta, kLongLen, kParentLen},
	            {"empty child of the child", &w.empty2_full, &w.empty2_delta, kChildLen, kChildLen}};
	for (const auto& leg : legs) {
		const Spx1 v = Spx1Parse(*leg.full, e.geo);
		CHECK_MSG(v.length == leg.L && v.origin == leg.O && v.backend == 1, "GD1 %s: the full save reads L %lld, origin %lld",
		          leg.what, static_cast<long long>(v.length), static_cast<long long>(v.origin));
		const std::vector<uint8_t> want = ExpectedDelta(*leg.full, e.geo);
		CHECK_MSG(!want.empty() && want.size() == kDeltaHeader + e.geo.hidden +
		                                              static_cast<size_t>(leg.L - leg.O) * e.geo.BytesPerToken(),
		          "GD1 %s: the expected delta is %zu bytes", leg.what, want.size());
		CHECK_MSG(*leg.delta == want, "GD1 %s: the delta (%zu bytes) is not the bytes its full save implies (%zu bytes)",
		          leg.what, leg.delta->size(), want.size());
	}
	// §4.1: a nested prefix saves the same delta however it was built: restored from its delta onto the parent
	// (2 pages shared), and restored privately from its full save with no hint (its rows [0, origin) are its own).
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD1: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const RestoredPrefix from_delta = RestorePrefix(rig, w.child_delta, parent.p);
	CHECK_MSG(from_delta.status == GS::SSLM_OK && from_delta.p && from_delta.shared == 2 &&
	              SaveDelta(e, from_delta.p) == w.child_delta,
	          "GD1: the delta of a prefix restored from its delta (%s, %u shared) is not the child's delta",
	          Name(from_delta.status), from_delta.shared);
	const RestoredPrefix priv = RestorePrefix(rig, w.child_full);
	CHECK_MSG(priv.status == GS::SSLM_OK && priv.p && priv.shared == 0 && SaveDelta(e, priv.p) == w.child_delta,
	          "GD1: the delta of a prefix restored privately from its full save (%s, %u shared) is not the child's delta",
	          Name(priv.status), priv.shared);
	// The header's state fields come through the restore (the CPU's D7 leg): five distinct saturation counts
	// forged into the delta and re-sealed are the counts the restored prefix saves, and its own delta is the
	// forged delta. One of the fixture's own counts is zero (the k-channel landing count), so that count
	// zeroed on the way through the restore reads the same without this.
	{
		std::vector<uint8_t> x = w.child_delta;
		const uint64_t want[5] = {3, 5, 7, 11, 13};
		for (int i = 0; i < 5; ++i) Put64(x, kOffSat + 8 * static_cast<size_t>(i), want[i]);
		Redigest(x);
		const RestoredPrefix r = RestorePrefix(rig, x, parent.p);
		CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == static_cast<uint32_t>(kParentLen / e.geo.B),
		          "GD1: a delta with forged saturation counts: %s, %u shared", Name(r.status), r.shared);
		if (r.p) {
			const Spx1 v = Spx1Parse(SavePrefix(e, r.p), e.geo);
			bool same = true;
			for (int i = 0; i < 5; ++i) same = same && v.counts[i] == want[i];
			CHECK_MSG(same, "GD1: the prefix restored from the forged delta saves counts %llu %llu %llu %llu %llu (want 3 5 7 11 13)",
			          static_cast<unsigned long long>(v.counts[0]), static_cast<unsigned long long>(v.counts[1]),
			          static_cast<unsigned long long>(v.counts[2]), static_cast<unsigned long long>(v.counts[3]),
			          static_cast<unsigned long long>(v.counts[4]));
			CHECK_MSG(SaveDelta(e, r.p) == x, "GD1: the delta of the prefix restored from the forged delta is not the forged delta");
		}
	}
}

// ---- GD2: the save's refusals ----------------------------------------------------------------------------------

void Gd2(const Env& e, const World& w) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	SslmGpuPrefixHandle* root = Prefix(rig, w.pt);
	SslmGpuPrefixHandle* child = root ? Child(rig, root, w.ct) : nullptr;
	SslmGpuPrefixHandle* open = root ? Child(rig, root, w.ct, false) : nullptr;
	if (!root || !child || !open) return;
	size_t n = 7;
	std::vector<uint8_t> buf(w.child_delta.size(), 0x5C);
	CHECK_MSG(sslm_gpu_prefix_save_delta(e.ctx, child, buf.data(), nullptr) == KV, "GD2: a null size slot");
	CHECK_MSG(sslm_gpu_prefix_save_delta(nullptr, child, nullptr, &n) == KV && n == 7, "GD2: a null context (size %zu)", n);
	CHECK_MSG(sslm_gpu_prefix_save_delta(e.ctx, nullptr, nullptr, &n) == KV && n == 7, "GD2: a null prefix (size %zu)", n);
	GS st = sslm_gpu_prefix_save_delta(e.ctx, open, nullptr, &n);
	CHECK_MSG(st == GS::SSLM_GPU_PREFIX_REJECTED && n == 7, "GD2: an unfrozen prefix: %s (size %zu)", Name(st), n);
	st = sslm_gpu_prefix_save_delta(e.ctx, root, nullptr, &n);
	CHECK_MSG(st == GS::SSLM_GPU_PREFIX_REJECTED && n == 7, "GD2: a root prefix (origin 0): %s (size %zu)", Name(st), n);
	n = w.child_delta.size() - 1;
	st = sslm_gpu_prefix_save_delta(e.ctx, child, buf.data(), &n);
	bool untouched = true;
	for (uint8_t b : buf) untouched = untouched && b == 0x5C;
	CHECK_MSG(st == GS::SSLM_OUTPUT_BUFFER_TOO_SMALL && n == w.child_delta.size() && untouched,
	          "GD2: a buffer one byte short: %s, size %zu (want %zu), buffer %s", Name(st), n, w.child_delta.size(),
	          untouched ? "untouched" : "written");
	// A buffer larger than the size: the size slot is set to the size (every other save of this cell passes
	// exactly the size, which a slot left alone would also read), the bytes are the delta (sealed over its own
	// size, not the caller's), and the bytes past the size are not written.
	{
		const size_t need = w.child_delta.size(), extra = 64;
		std::vector<uint8_t> big(need + extra, 0x5C);
		n = big.size();
		st = sslm_gpu_prefix_save_delta(e.ctx, child, big.data(), &n);
		bool tail = true;
		for (size_t i = need; i < big.size(); ++i) tail = tail && big[i] == 0x5C;
		const bool bytes = std::memcmp(big.data(), w.child_delta.data(), need) == 0;
		CHECK_MSG(st == GS::SSLM_OK && n == need, "GD2: a buffer %zu bytes larger: %s, size slot %zu (want %zu)", extra, Name(st),
		          n, need);
		CHECK_MSG(bytes && tail, "GD2: a buffer %zu bytes larger: the first %zu bytes %s the delta, the tail %s", extra, need,
		          bytes ? "are" : "are NOT", tail ? "untouched" : "written");
	}
	// A prefix of another context (the first argument refusal: neither the size slot nor the buffer is written).
	SslmGpuContext* other_ctx = nullptr;
	const GS cs = sslm_gpu_context_create(GpuContextConfig{}, &other_ctx);
	CHECK_MSG(cs == GS::SSLM_OK && other_ctx, "GD2: a second context: %s", Name(cs));
	if (cs == GS::SSLM_OK && other_ctx) {
		n = 7;
		st = sslm_gpu_prefix_save_delta(other_ctx, child, nullptr, &n);
		CHECK_MSG(st == KV && n == 7, "GD2: a prefix of another context: %s (size %zu)", Name(st), n);
		n = buf.size();
		st = sslm_gpu_prefix_save_delta(other_ctx, child, buf.data(), &n);
		untouched = true;
		for (uint8_t b : buf) untouched = untouched && b == 0x5C;
		CHECK_MSG(st == KV && n == buf.size() && untouched, "GD2: a prefix of another context, with a buffer: %s, buffer %s",
		          Name(st), untouched ? "untouched" : "written");
		sslm_gpu_context_destroy(other_ctx);
	}
	// Never Busy (§13.2: host-only, nothing submitted): beside a Submitted sequence the save is OK and its bytes
	// are the delta's (pcg_cell_busy's 3.4 is this leg for the full save).
	const SubmittedSeq sub = MakeSubmitted(rig);
	st = GS::SSLM_DEVICE_LOST;
	const std::vector<uint8_t> busy_delta = SaveDelta(e, child, &st);
	CHECK_MSG(sub.ok && st == GS::SSLM_OK && busy_delta == w.child_delta,
	          "GD2: save_delta beside a Submitted sequence: %s, %zu bytes (want SSLM_OK and the child's %zu)", Name(st),
	          busy_delta.size(), w.child_delta.size());
	if (sub.h) CHECK(Drain(e, sub.h) == GS::SSLM_OK);
}

// ---- GD3, GD5, GD9, GD13: restores that succeed -----------------------------------------------------------------

// Restores `delta` onto `parent` into `into`'s pool and grades it against the saved prefix's full save and tokens.
SslmGpuPrefixHandle* RestoreAndGrade(const Env& e, Rig& into, const std::vector<uint8_t>& delta, SslmGpuPrefixHandle* parent,
                                     const std::vector<uint8_t>& full, int64_t L, int64_t want_shared,
                                     const std::vector<int32_t>* tokens, int32_t last, const char* what) {
	const uint32_t before = FreePages(into);
	const RestoredPrefix r = RestorePrefix(into, delta, parent);
	CHECK_MSG(r.status == GS::SSLM_OK && r.p, "%s: restore %s", what, Name(r.status));
	if (!r.p) return nullptr;
	const uint32_t after = FreePages(into);
	const int64_t drawn = e.geo.PrefixPages(L) - want_shared;
	CHECK_MSG(r.shared == static_cast<uint32_t>(want_shared), "%s: %u pages shared (want %lld)", what, r.shared,
	          static_cast<long long>(want_shared));
	CHECK_MSG(static_cast<int64_t>(before) - static_cast<int64_t>(after) == drawn, "%s: free pages %u -> %u (want %lld drawn)",
	          what, before, after, static_cast<long long>(drawn));
	const std::vector<uint8_t> again = SavePrefix(e, r.p);
	CHECK_MSG(again == full, "%s: the restored prefix's full save (%zu bytes) is not the saved prefix's (%zu bytes)", what,
	          again.size(), full.size());
	if (tokens) {
		const std::vector<int32_t> got = AdopterTokens(into, r.p, L, kDecode, last);
		CHECK_MSG(got == *tokens, "%s: the restored prefix's adopter does not decode the saved prefix's adopter's tokens", what);
	}
	return r.p;
}

void Gd3(const Env& e, const World& w) {
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD3: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	SslmGpuPrefixHandle* c = RestoreAndGrade(e, rig, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B,
	                                         &w.child_tokens, w.ct.back(), "GD3 (the parent's pool)");
	if (!c) return;
	const std::vector<uint32_t> pp = TablePages(parent.p), cp = TablePages(c);
	const size_t s = static_cast<size_t>(kParentLen / e.geo.B);
	bool lead = pp.size() >= s && cp.size() == static_cast<size_t>(e.geo.PrefixPages(kChildLen));
	for (size_t i = 0; lead && i < s; ++i) lead = pp[i] == cp[i];
	for (size_t i = s; lead && i < cp.size(); ++i) {
		for (uint32_t page : pp) lead = lead && page != cp[i];
	}
	CHECK_MSG(lead, "GD3: the restored table (%zu entries) leads with the parent's %zu full pages and maps no other of its pages",
	          cp.size(), s);
	// A second restore onto the same parent (its rows digest is already computed) gives the same prefix.
	RestoreAndGrade(e, rig, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B, nullptr, 0,
	                "GD3 (a second restore onto the parent)");
	// A child whose own rows [40, 110) cross four page boundaries (48, 64, 80, 96) and end on a partial page: 2
	// pages shared, 5 drawn, every one of them cut from the delta at its own boundary (a scatter that is right
	// for three cuts and then stops cutting is wrong on the fourth).
	CHECK_MSG(e.geo.B == 16 && e.geo.PrefixPages(kLongLen) == 7 && (kLongLen - kParentLen) / e.geo.B >= 4 &&
	              kLongLen % e.geo.B != 0,
	          "GD3: pkv_def's B is %lld (want 16)", static_cast<long long>(e.geo.B));
	RestoreAndGrade(e, rig, w.long_delta, parent.p, w.long_full, kLongLen, kParentLen / e.geo.B, &w.long_tokens, w.lt.back(),
	                "GD3 (a child whose rows cross four page boundaries)");
}

// §4.2 item 4, memory safety: neither reader reads a byte past the blob, and neither writer writes one past the
// size it reported. Each blob is copied so that it ends on the last byte of a committed page with a PAGE_NOACCESS
// page after it (GuardedBytes) and restored from there; then the restored prefix's saves are written into
// buffers placed the same way. A wrong read or write here is an access violation, not a failed check: the cell
// prints the blob it is about to restore, and the crash note (pcg_helpers.h) names the buffer when it dies.
void Gd3Guard(const Env& e, const World& w) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	const RestoredPrefix child = RestorePrefix(rig, w.child_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p && child.status == GS::SSLM_OK && child.p,
	          "GD3 (guard page): the parent's and the child's restores: %s, %s", Name(parent.status), Name(child.status));
	if (!parent.p || !child.p) return;
	const struct {
		const char* what;
		const std::vector<uint8_t>* blob;
		SslmGpuPrefixHandle* parent;
		const std::vector<uint8_t>* full;
		const std::vector<uint8_t>* delta;  // what the restored prefix's save_delta must give (null for the root)
		int64_t L, shared;
	} legs[] = {
	    {"the long child's delta (its last page partial)", &w.long_delta, parent.p, &w.long_full, &w.long_delta, kLongLen,
	     kParentLen / e.geo.B},
	    {"the grandchild's delta (a page-aligned origin)", &w.grand_delta, child.p, &w.grand_full, &w.grand_delta, kGrandLen,
	     kChildLen / e.geo.B},
	    {"an empty child's delta (no rows)", &w.empty_delta, parent.p, &w.empty_full, &w.empty_delta, kParentLen,
	     kParentLen / e.geo.B},
	    {"the long child's SPX1", &w.long_full, nullptr, &w.long_full, &w.long_delta, kLongLen, 0},
	    {"the parent's SPX1 (a root)", &w.parent_full, nullptr, &w.parent_full, nullptr, kParentLen, 0},
	};
	for (const auto& leg : legs) {
		const GuardedBytes g(*leg.blob);
		CHECK_MSG(g.p != nullptr, "GD3 (guard page): %s: no guarded copy of %zu bytes", leg.what, leg.blob->size());
		if (!g.p) continue;
		std::printf("GD3 (guard page): restoring %s, %zu bytes ending at a no-access page\n", leg.what, g.n);
		std::fflush(stdout);
		const uint32_t before = FreePages(rig);
		RestoredPrefix r;
		{
			const CrashNote note(std::string("the restore of ") + leg.what + " from a copy ending at a guard page");
			r = RestorePrefixAt(rig, g.p, g.n, leg.parent);
		}
		const uint32_t after = FreePages(rig);
		CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == static_cast<uint32_t>(leg.shared) &&
		              static_cast<int64_t>(before) - static_cast<int64_t>(after) == e.geo.PrefixPages(leg.L) - leg.shared,
		          "GD3 (guard page): %s: restore %s, %u shared (want %lld), free pages %u -> %u", leg.what, Name(r.status),
		          r.shared, static_cast<long long>(leg.shared), before, after);
		if (!r.p) continue;
		// The full save, into a buffer of exactly its size ending at a guard page.
		size_t need = 0;
		const GS q = sslm_gpu_prefix_save(e.ctx, r.p, nullptr, &need);
		GuardedBytes out(need);
		size_t n = need;
		GS st = GS::SSLM_DEVICE_LOST;
		if (out.p) {
			const CrashNote note(std::string("sslm_gpu_prefix_save of ") + leg.what + " into a buffer ending at a guard page");
			st = sslm_gpu_prefix_save(e.ctx, r.p, out.p, &n);
		}
		CHECK_MSG(q == GS::SSLM_OUTPUT_BUFFER_TOO_SMALL && st == GS::SSLM_OK && n == need && out.Bytes() == *leg.full,
		          "GD3 (guard page): %s: the full save: size query %s (%zu bytes, want %zu), save %s", leg.what, Name(q), need,
		          leg.full->size(), Name(st));
		// Its delta (SaveDelta writes at a guard page too).
		if (leg.delta) {
			CHECK_MSG(SaveDelta(e, r.p) == *leg.delta, "GD3 (guard page): %s: the restored prefix's delta", leg.what);
		}
	}
}

// P1 holds at any origin; every other leg's origin is 40 or 64. Here an origin under one page (5: nothing is
// shared, and the parent's five rows are copied into the child's first page) and one of exactly one page (B: one
// page shared, no parent row copied), each a parent and child built for it, saved, and restored in a fresh pool.
void Gd3Origins(const Env& e) {
	const int32_t own = 30;
	CHECK_MSG(e.geo.B > 5, "GD3 (origins): pkv_def's B is %lld (want more than 5)", static_cast<long long>(e.geo.B));
	for (const int64_t O : {int64_t{5}, static_cast<int64_t>(e.geo.B)}) {
		const std::string what = "GD3 (origin " + std::to_string(O) + ")";
		Rig rig(e, 48);
		if (!rig.pool) return;
		const std::vector<int32_t> pt = PrefixTokens(static_cast<int32_t>(O), 11), ct = PrefixTokens(own, 12);
		SslmGpuPrefixHandle* parent = Prefix(rig, pt);
		SslmGpuPrefixHandle* child = parent ? Child(rig, parent, ct) : nullptr;
		CHECK_MSG(parent && child, "%s: the parent and its child of %d more", what.c_str(), own);
		if (!parent || !child) continue;
		const std::vector<uint8_t> full = SavePrefix(e, child), delta = SaveDelta(e, child), pfull = SavePrefix(e, parent);
		CHECK_MSG(!delta.empty() && delta == ExpectedDelta(full, e.geo), "%s: the delta (%zu bytes) is not the bytes its full save implies",
		          what.c_str(), delta.size());
		const std::vector<int32_t> tokens = AdopterTokens(rig, child, O + own, kDecode, ct.back());
		CHECK_MSG(tokens.size() == static_cast<size_t>(kDecode), "%s: the child's adopter decoded %zu tokens", what.c_str(),
		          tokens.size());
		Rig fresh(e, 48);
		if (!fresh.pool) return;
		const RestoredPrefix rp = RestorePrefix(fresh, pfull);
		CHECK_MSG(rp.status == GS::SSLM_OK && rp.p, "%s: the parent's restore: %s", what.c_str(), Name(rp.status));
		if (!rp.p) continue;
		RestoreAndGrade(e, fresh, delta, rp.p, full, O + own, O / e.geo.B, &tokens, ct.back(), what.c_str());
	}
}

// No reader or writer assumes alignment: the long child's delta restored from offsets 1, 3 and 7 of a heap block,
// and each restored prefix's delta saved to the same offset of another. (The guard-page copies happen to start
// 8-aligned; nothing here depends on the adapter.)
void Gd3Odd(const Env& e, const World& w) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD3 (odd addresses): the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const size_t size = w.long_delta.size();
	for (const size_t off : {size_t{1}, size_t{3}, size_t{7}}) {
		std::vector<uint8_t> at(off + size);
		std::memcpy(at.data() + off, w.long_delta.data(), size);
		const RestoredPrefix r = RestorePrefixAt(rig, at.data() + off, size, parent.p);
		CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == static_cast<uint32_t>(kParentLen / e.geo.B),
		          "GD3 (odd addresses): the delta at offset %zu: %s, %u shared", off, Name(r.status), r.shared);
		if (!r.p) continue;
		std::vector<uint8_t> out(off + size, 0);
		size_t n = size;
		const GS st = sslm_gpu_prefix_save_delta(e.ctx, r.p, out.data() + off, &n);
		CHECK_MSG(st == GS::SSLM_OK && n == size && std::memcmp(out.data() + off, w.long_delta.data(), size) == 0,
		          "GD3 (odd addresses): save_delta to offset %zu: %s, %zu bytes (want %zu)", off, Name(st), n, size);
		CHECK_MSG(SavePrefix(e, r.p) == w.long_full, "GD3 (odd addresses): the full save of the prefix restored from offset %zu",
		          off);
	}
}

// P1's parent kinds that are not restores (their mirror rows come from prefill and the freeze, not the restore's
// scatter): a prefill-built parent, and the original begin_from child as the grandchild's parent.
void Gd3Direct(const Env& e, const World& w) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	SslmGpuPrefixHandle* parent = Prefix(rig, w.pt);
	SslmGpuPrefixHandle* child = parent ? Child(rig, parent, w.ct) : nullptr;
	if (!parent || !child) return;
	RestoreAndGrade(e, rig, w.child_delta, parent, w.child_full, kChildLen, kParentLen / e.geo.B, &w.child_tokens, w.ct.back(),
	                "GD3 (a prefill-built parent, never restored)");
	RestoreAndGrade(e, rig, w.grand_delta, child, w.grand_full, kGrandLen, kChildLen / e.geo.B, &w.grand_tokens, w.gt.back(),
	                "GD3 (the begin_from child as the parent)");
}

// ---- GD11: the rows digest cache, single thread ------------------------------------------------------------------

void Gd11(const Env& e, const World& w) {
	{
		Rig rig(e, 48);
		if (!rig.pool) return;
		SslmGpuPrefixHandle* parent = Prefix(rig, w.pt);
		SslmGpuPrefixHandle* used = parent ? Child(rig, parent, w.ct) : nullptr;   // a parent first, then saved
		SslmGpuPrefixHandle* saved = parent ? Child(rig, parent, w.ct) : nullptr;  // saved first, then a parent
		if (!parent || !used || !saved) return;
		// (a) The child is a parent first (its whole-length digest is computed and kept), then its delta is
		// saved: the delta's digest is over [0, origin), not the kept one.
		RestoreAndGrade(e, rig, w.grand_delta, used, w.grand_full, kGrandLen, kChildLen / e.geo.B, nullptr, 0,
		                "GD11 (a): the grandchild onto the child");
		CHECK_MSG(SaveDelta(e, used) == w.child_delta, "GD11 (a): save_delta of a child already used as a parent");
		// (b) The other order on a fresh child: save_delta first, then the child is the grandchild's parent.
		CHECK_MSG(SaveDelta(e, saved) == w.child_delta, "GD11 (b): save_delta of a fresh child");
		RestoreAndGrade(e, rig, w.grand_delta, saved, w.grand_full, kGrandLen, kChildLen / e.geo.B, nullptr, 0,
		                "GD11 (b): the grandchild onto a child whose delta was saved first");
		CHECK_MSG(SaveDelta(e, saved) == w.child_delta, "GD11 (b): save_delta again, after the child was a parent");
	}
	{
		// (c) A parent offered while it is still open and one token short, then finished and frozen: nothing
		// computed for the open handle may stand once it is frozen.
		Rig rig(e, 32);
		if (!rig.pool) return;
		SslmGpuPrefixHandle* p = nullptr;
		GS st = sslm_gpu_prefix_begin(rig.ctx, rig.model, rig.pool, static_cast<int32_t>(kParentLen), &p);
		const std::vector<int32_t> head(w.pt.begin(), w.pt.end() - 1), tail(w.pt.end() - 1, w.pt.end());
		if (st == GS::SSLM_OK) st = PrefixPrefillAll(rig.ctx, p, head, 0, rig.e.full_budget);
		CHECK_MSG(st == GS::SSLM_OK, "GD11 (c): the open parent of %zu tokens: %s", head.size(), Name(st));
		if (st != GS::SSLM_OK) {
			if (Real(p)) sslm_gpu_prefix_release(rig.ctx, p);
			return;
		}
		rig.Prefix(p);
		const uint32_t before = FreePages(rig);
		Refused(RestorePrefix(rig, w.child_delta, p), kParentMismatch, "GD11 (c): the parent while open and one token short");
		CHECK_MSG(FreePages(rig) == before, "GD11 (c): the refusal drew pages");
		st = PrefixPrefillAll(rig.ctx, p, tail, 0, rig.e.full_budget);
		if (st == GS::SSLM_OK) st = sslm_gpu_prefix_freeze(rig.ctx, p);
		CHECK_MSG(st == GS::SSLM_OK && SavePrefix(e, p) == w.parent_full,
		          "GD11 (c) precondition: the finished parent saves the parent's bytes (%s)", Name(st));
		RestoreAndGrade(e, rig, w.child_delta, p, w.child_full, kChildLen, kParentLen / e.geo.B, &w.child_tokens, w.ct.back(),
		                "GD11 (c): the same handle once finished and frozen");
	}
	{
		// (d) A child begun and frozen from a parent whose rows digest is already kept (a restore onto the
		// parent came first), then used as a parent itself: its digest is its own, over its whole length, and
		// nothing of the parent's cache came with begin_from. In every other leg a child is begun before any
		// restore has touched its parent.
		Rig rig(e, 48);
		if (!rig.pool) return;
		SslmGpuPrefixHandle* parent = Prefix(rig, w.pt);
		if (!parent) return;
		RestoreAndGrade(e, rig, w.child_delta, parent, w.child_full, kChildLen, kParentLen / e.geo.B, nullptr, 0,
		                "GD11 (d): the child onto the parent (the parent's digest is kept from here)");
		SslmGpuPrefixHandle* late = Child(rig, parent, w.ct);
		CHECK_MSG(late != nullptr, "GD11 (d): a child begun after the parent's digest was kept");
		if (!late) return;
		RestoreAndGrade(e, rig, w.grand_delta, late, w.grand_full, kGrandLen, kChildLen / e.geo.B, &w.grand_tokens, w.gt.back(),
		                "GD11 (d): the grandchild onto a child begun after the parent's digest was kept");
		CHECK_MSG(SaveDelta(e, late) == w.child_delta, "GD11 (d): that child's own delta");
		// And the parent's kept digest still stands: the child's delta restores onto it again.
		RestoreAndGrade(e, rig, w.child_delta, parent, w.child_full, kChildLen, kParentLen / e.geo.B, nullptr, 0,
		                "GD11 (d): the child onto the parent again");
	}
}

// ---- GD12: real exhaustion, the exact fit, the order, the zero draw -----------------------------------------------

void Gd12(const Env& e, const World& w) {
	const uint32_t parent_pages = static_cast<uint32_t>(e.geo.PrefixPages(kParentLen));  // 3
	const uint32_t s = static_cast<uint32_t>(kParentLen / e.geo.B);                      // 2
	const uint32_t drawn = static_cast<uint32_t>(e.geo.PrefixPages(kChildLen)) - s;      // 2
	{
		// One page short: the parent and drawn - 1 free pages.
		Rig rig(e, parent_pages + drawn - 1);
		if (!rig.pool) return;
		const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
		CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD12: the parent's restore: %s", Name(parent.status));
		if (parent.p) {
			const uint32_t before = FreePages(rig);
			const RestoredPrefix r = RestorePrefix(rig, w.child_delta, parent.p);
			Refused(r, GS::SSLM_GPU_KV_POOL_EXHAUSTED, "GD12: a pool one page short");
			const uint32_t after = FreePages(rig);
			CHECK_MSG(before == drawn - 1 && after == before, "GD12: one page short: free pages %u -> %u (want %u both)", before,
			          after, drawn - 1);
			// Nothing was shared either: the parent's release makes the pool whole.
			Drop(rig, parent.p);
			const uint32_t whole = FreePages(rig);
			CHECK_MSG(whole == parent_pages + drawn - 1, "GD12: one page short: %u pages free once the parent is released", whole);
		}
	}
	{
		// An exact fit: the draw counts the shared pages out (ceil(L/B) - s, not ceil(L/B)).
		Rig rig(e, parent_pages + drawn);
		if (!rig.pool) return;
		const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
		CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD12: the parent's restore: %s", Name(parent.status));
		if (parent.p) {
			const RestoredPrefix r = RestorePrefix(rig, w.child_delta, parent.p);
			const uint32_t left = FreePages(rig);
			CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == s && left == 0,
			          "GD12: an exact fit: %s, %u shared, %u pages free (want SSLM_OK, %u, 0)", Name(r.status), r.shared, left, s);
			if (r.p) CHECK_MSG(SavePrefix(e, r.p) == w.child_full, "GD12: an exact fit: the restored prefix's full save");
		}
	}
	{
		// §4.2 item 2: a parent refusal outranks exhaustion. The true parent, a wrong parent of the origin's
		// length, and one page free (the restore needs two).
		Rig rig(e, 2 * parent_pages + drawn - 1);
		if (!rig.pool) return;
		const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
		SslmGpuPrefixHandle* other = Prefix(rig, PrefixTokens(40, 9));
		CHECK_MSG(parent.p && other, "GD12: the order leg's candidates");
		if (parent.p && other) {
			const uint32_t before = FreePages(rig);
			Refused(RestorePrefix(rig, w.child_delta, other), kParentMismatch, "GD12: a wrong parent and a pool one page short");
			Refused(RestorePrefix(rig, w.child_delta, nullptr), kParentMismatch, "GD12: no parent and a pool one page short");
			Refused(RestorePrefix(rig, w.child_delta, parent.p), GS::SSLM_GPU_KV_POOL_EXHAUSTED,
			        "GD12: the true parent and a pool one page short");
			const uint32_t after = FreePages(rig);
			CHECK_MSG(before == drawn - 1 && after == before, "GD12: the order leg: free pages %u -> %u (want %u both)", before,
			          after, drawn - 1);
		}
	}
	{
		// The zero draw: an empty child of the 64-token child (origin == L == 4B) owns no page. Every page is
		// shared, none drawn, in a pool with no free page at all.
		const uint32_t child_pages = static_cast<uint32_t>(e.geo.PrefixPages(kChildLen));  // 4
		CHECK_MSG(w.empty2_delta.size() == kDeltaHeader + e.geo.hidden && kChildLen % e.geo.B == 0,
		          "GD12: the empty child of the child's delta is %zu bytes", w.empty2_delta.size());
		Rig rig(e, child_pages);
		if (!rig.pool) return;
		const RestoredPrefix child = RestorePrefix(rig, w.child_full);
		const uint32_t left = FreePages(rig);
		CHECK_MSG(child.status == GS::SSLM_OK && child.p && left == 0, "GD12: the child's restore: %s, %u pages free",
		          Name(child.status), left);
		if (child.p) {
			SslmGpuPrefixHandle* z = RestoreAndGrade(e, rig, w.empty2_delta, child.p, w.empty2_full, kChildLen, child_pages,
			                                         nullptr, 0, "GD12 (the zero draw: an empty child at a page-aligned origin)");
			if (z) {
				const std::vector<uint32_t> cp = TablePages(child.p), zp = TablePages(z);
				CHECK_MSG(cp.size() == child_pages && zp == cp, "GD12: the zero-draw prefix maps %zu pages, the child %zu, %s",
				          zp.size(), cp.size(), zp == cp ? "the same" : "not the same");
			}
		}
	}
	{
		// The parent in another pool of the model: nothing is shared, so the restore draws ceil(L/B) pages. An
		// exact fit (a pool of exactly that many pages: OK, 0 shared, 0 free, the child's bytes), and one page
		// short (EXHAUSTED, nothing drawn in either pool).
		const uint32_t child_pages = static_cast<uint32_t>(e.geo.PrefixPages(kChildLen));  // 4
		Rig home(e, 16);
		if (!home.pool) return;
		const RestoredPrefix parent = RestorePrefix(home, w.parent_full);
		CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD12 (cross pool): the parent's restore: %s", Name(parent.status));
		if (parent.p) {
			const uint32_t home_before = FreePages(home);
			{
				Rig fit(e, child_pages);
				if (fit.pool) {
					const RestoredPrefix r = RestorePrefix(fit, w.child_delta, parent.p);
					const uint32_t left = FreePages(fit);
					CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == 0 && left == 0,
					          "GD12 (cross pool): an exact fit: %s, %u shared, %u pages free (want SSLM_OK, 0, 0)", Name(r.status),
					          r.shared, left);
					if (r.p) CHECK_MSG(SavePrefix(e, r.p) == w.child_full, "GD12 (cross pool): an exact fit: the full save");
				}
			}
			{
				Rig tight(e, child_pages - 1);
				if (tight.pool) {
					Refused(RestorePrefix(tight, w.child_delta, parent.p), GS::SSLM_GPU_KV_POOL_EXHAUSTED,
					        "GD12 (cross pool): one page short");
					const uint32_t left = FreePages(tight);
					CHECK_MSG(left == child_pages - 1, "GD12 (cross pool): one page short: %u of %u pages free", left,
					          child_pages - 1);
				}
			}
			const uint32_t home_after = FreePages(home);
			CHECK_MSG(home_after == home_before, "GD12 (cross pool): the parent's pool lost or gained pages (%u -> %u)",
			          home_before, home_after);
		}
	}
	{
		// The zero-draw prefix on the device: its adopter decodes the child's tokens (a pool with room for the
		// adopter's reserve).
		Rig rig(e, 32);
		if (!rig.pool) return;
		const RestoredPrefix child = RestorePrefix(rig, w.child_full);
		CHECK_MSG(child.status == GS::SSLM_OK && child.p, "GD12 (the zero draw, decoded): the child restores (%s)",
		          Name(child.status));
		if (child.p) {
			RestoreAndGrade(e, rig, w.empty2_delta, child.p, w.empty2_full, kChildLen, kChildLen / e.geo.B, &w.child_tokens,
			                w.ct.back(), "GD12 (the zero draw, decoded)");
		}
	}
}

// ---- GD16: the parent released after the restore ------------------------------------------------------------------

void Gd16(const Env& e, const World& w) {
	const uint32_t pool_pages = 32;
	Rig rig(e, pool_pages);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD16: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const RestoredPrefix c = RestorePrefix(rig, w.child_delta, parent.p);
	CHECK_MSG(c.status == GS::SSLM_OK && c.p && c.shared == static_cast<uint32_t>(kParentLen / e.geo.B),
	          "GD16: the restore: %s, %u shared", Name(c.status), c.shared);
	if (!c.p) return;
	const uint32_t with_both = FreePages(rig);
	Drop(rig, parent.p);
	// The parent's one private page (its partial page) returns; the two shared pages stay with the child.
	const uint32_t with_child = FreePages(rig);
	CHECK_MSG(with_child == with_both + 1, "GD16: free pages %u -> %u at the parent's release (want one page back)", with_both,
	          with_child);
	CHECK_MSG(SavePrefix(e, c.p) == w.child_full, "GD16: the full save after the parent's release");
	CHECK_MSG(SaveDelta(e, c.p) == w.child_delta, "GD16: the delta after the parent's release");
	CHECK_MSG(AdopterTokens(rig, c.p, kChildLen, kDecode, w.ct.back()) == w.child_tokens,
	          "GD16: the decode after the parent's release");
	Drop(rig, c.p);
	const uint32_t whole = FreePages(rig);
	CHECK_MSG(whole == pool_pages, "GD16: %u of %u pages free once both are released", whole, pool_pages);
}

void Gd5(const Env& e, const World& w) {
	Rig a(e, 16), b(e, 48);  // b holds four restored prefixes (17 pages) and an adopter's reserve, R(256) = 17 pages
	if (!a.pool || !b.pool) return;
	const RestoredPrefix parent = RestorePrefix(a, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD5: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const uint32_t a_before = FreePages(a);
	RestoreAndGrade(e, b, w.child_delta, parent.p, w.child_full, kChildLen, 0, &w.child_tokens, w.ct.back(),
	                "GD5 (a parent in another pool)");
	const uint32_t a_after = FreePages(a);
	CHECK_MSG(a_after == a_before, "GD5: the parent's pool lost or gained pages (%u -> %u)", a_before, a_after);
	// The copy from another pool at other lengths (above it is 40 rows: two full pages and a part). The child
	// restored in the parent's pool is the grandchild's parent, so the grandchild in the other pool copies 64
	// parent rows, four full pages, and the child's empty child copies every row it has; then the parent's empty
	// child (40 rows, none of its own).
	SslmGpuPrefixHandle* c1 = RestoreAndGrade(e, a, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B,
	                                         nullptr, 0, "GD5 (the child in the parent's pool)");
	const uint32_t a_mid = FreePages(a);
	if (c1) {
		RestoreAndGrade(e, b, w.grand_delta, c1, w.grand_full, kGrandLen, 0, &w.grand_tokens, w.gt.back(),
		                "GD5 (the grandchild onto a child in another pool: 64 parent rows copied)");
		RestoreAndGrade(e, b, w.empty2_delta, c1, w.empty2_full, kChildLen, 0, &w.child_tokens, w.ct.back(),
		                "GD5 (the child's empty child across pools: every row from the parent)");
	}
	RestoreAndGrade(e, b, w.empty_delta, parent.p, w.empty_full, kParentLen, 0, nullptr, 0,
	                "GD5 (the parent's empty child across pools)");
	const uint32_t a_end = FreePages(a);
	CHECK_MSG(a_end == a_mid, "GD5: the parents' pool lost or gained pages (%u -> %u)", a_mid, a_end);
}

void Gd9(const Env& e, const World& w) {
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD9: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	SslmGpuPrefixHandle* c = RestoreAndGrade(e, rig, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B,
	                                         nullptr, 0, "GD9 (the child)");
	if (!c) return;
	RestoreAndGrade(e, rig, w.grand_delta, c, w.grand_full, kGrandLen, kChildLen / e.geo.B, &w.grand_tokens, w.gt.back(),
	                "GD9 (the grandchild onto the restored child)");
	// The grandchild's delta is refused on the parent (its origin is the child's length).
	const uint32_t before = FreePages(rig);
	Refused(RestorePrefix(rig, w.grand_delta, parent.p), kParentMismatch, "GD9: the grandchild's delta onto its grandparent");
	CHECK_MSG(FreePages(rig) == before, "GD9: the refusal drew pages");
}

void Gd13(const Env& e, const World& w) {
	CHECK_MSG(w.empty_delta.size() == kDeltaHeader + e.geo.hidden, "GD13: an empty child's delta is %zu bytes (want %zu)",
	          w.empty_delta.size(), kDeltaHeader + e.geo.hidden);
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD13: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	RestoreAndGrade(e, rig, w.empty_delta, parent.p, w.empty_full, kParentLen, kParentLen / e.geo.B, nullptr, 0,
	                "GD13 (an empty child)");
}

// ---- GD4: the parent is required ---------------------------------------------------------------------------------

void Gd4(const Env& e, const World& w, const std::string& fixture) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	SslmGpuPrefixHandle* other = Prefix(rig, PrefixTokens(40, 9));         // the origin's length, other rows
	SslmGpuPrefixHandle* longer = Prefix(rig, PrefixTokens(41, 3));        // another length
	SslmGpuPrefixHandle* open = BudgetPrefix(rig, w.pt, false);            // the parent's tokens, not frozen
	CHECK_MSG(parent.p && other && longer && open, "GD4: the candidates");
	if (!parent.p || !other || !longer || !open) return;
	const uint32_t before = FreePages(rig);
	Refused(RestorePrefix(rig, w.child_delta, nullptr), kParentMismatch, "GD4: no parent");
	Refused(RestorePrefix(rig, w.child_delta, other), kParentMismatch, "GD4: a parent of the origin's length with other rows");
	Refused(RestorePrefix(rig, w.child_delta, longer), kParentMismatch, "GD4: a parent of another length");
	Refused(RestorePrefix(rig, w.child_delta, open), kParentMismatch, "GD4: a parent that is not frozen");
	// The reader's refusals come first: a malformed delta with no parent is not a parent mismatch.
	std::vector<uint8_t> flipped = w.child_delta;
	flipped.back() ^= 0x01;
	Refused(RestorePrefix(rig, flipped, nullptr), KV, "GD4: a delta with a bad digest and no parent");
	const uint32_t after_first = FreePages(rig);
	CHECK_MSG(after_first == before, "GD4: a refusal drew pages (%u -> %u)", before, after_first);
	// A parent of another model handle (§13.2 "this context and model"): the same file loaded a second time on
	// this context, and in a pool of it a parent with the parent's very rows (its full save is the parent's).
	{
		GpuModelFixture fx2;
		const bool opened = fx2.Open(fixture, e.ctx);
		CHECK_MSG(opened, "GD4: a second model handle of %s did not open", fixture.c_str());
		if (opened) {
			{
				Rig rm(e, 16, nullptr, fx2.model);
				SslmGpuPrefixHandle* pm = rm.pool ? Prefix(rm, w.pt) : nullptr;
				CHECK_MSG(pm && SavePrefix(e, pm) == w.parent_full,
				          "GD4 precondition: the other model handle's parent saves the parent's bytes");
				if (pm) Refused(RestorePrefix(rig, w.child_delta, pm), kParentMismatch, "GD4: a parent of another model handle");
			}
			fx2.Close();
		}
	}
	// A parent of another context (and so of another model handle too), again with the parent's rows.
	{
		SslmGpuContext* ctx2 = nullptr;
		const GS cs = sslm_gpu_context_create(GpuContextConfig{}, &ctx2);
		CHECK_MSG(cs == GS::SSLM_OK && ctx2, "GD4: a second context: %s", Name(cs));
		if (cs == GS::SSLM_OK && ctx2) {
			GpuModelFixture fx3;
			const bool opened = fx3.Open(fixture, ctx2);
			CHECK_MSG(opened, "GD4: the second context's model did not open");
			if (opened) {
				{
					Rig rc(e, 16, ctx2, fx3.model);
					SslmGpuPrefixHandle* pc = rc.pool ? Prefix(rc, w.pt) : nullptr;
					std::vector<uint8_t> pc_full;
					if (pc) {
						size_t need = 0;
						(void)sslm_gpu_prefix_save(ctx2, pc, nullptr, &need);
						pc_full.resize(need);
						if (sslm_gpu_prefix_save(ctx2, pc, pc_full.data(), &need) != GS::SSLM_OK) pc_full.clear();
					}
					CHECK_MSG(pc && pc_full == w.parent_full,
					          "GD4 precondition: the other context's parent saves the parent's bytes");
					if (pc) Refused(RestorePrefix(rig, w.child_delta, pc), kParentMismatch, "GD4: a parent of another context");
				}
				fx3.Close();
			}
			sslm_gpu_context_destroy(ctx2);
		}
	}
	// The shared-pages slot is optional (gpu_1p0.h): a refusal with none given. Every other restore of this cell
	// passes the slot.
	{
		const CrashNote note("GD4: a refused delta restore with a null out_shared_pages");
		SslmGpuPrefixHandle* out = OutSentinel<SslmGpuPrefixHandle>();
		const GS st = sslm_gpu_prefix_restore(rig.ctx, rig.model, rig.pool, w.child_delta.data(), w.child_delta.size(), nullptr,
		                                      &out, nullptr);
		CHECK_MSG(st == kParentMismatch && out == nullptr, "GD4: no parent and no shared-pages slot: %s, out-handle %s", Name(st),
		          out == nullptr ? "null" : "not null");
		if (Real(out)) rig.Prefix(out);
	}
	const uint32_t after_all = FreePages(rig);
	CHECK_MSG(after_all == before, "GD4: a refusal drew pages (%u -> %u)", before, after_all);
	// And the true parent still restores it.
	RestoreAndGrade(e, rig, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B, nullptr, 0,
	                "GD4 (the true parent, after the refusals)");
	// A success with no shared-pages slot: the same prefix.
	{
		const CrashNote note("GD4: a delta restore with a null out_shared_pages");
		SslmGpuPrefixHandle* out = OutSentinel<SslmGpuPrefixHandle>();
		const GS st = sslm_gpu_prefix_restore(rig.ctx, rig.model, rig.pool, w.child_delta.data(), w.child_delta.size(), parent.p,
		                                      &out, nullptr);
		SslmGpuPrefixHandle* p = rig.Prefix(out);
		CHECK_MSG(st == GS::SSLM_OK && p, "GD4: the true parent and no shared-pages slot: %s", Name(st));
		if (p) CHECK_MSG(SavePrefix(e, p) == w.child_full, "GD4: the restore with no shared-pages slot: the full save");
	}
}

// Busy's place in the order (§13.2; gpu_1p0.h: after the argument refusals, before the blob is read, so before
// the reader's verdicts and the parent check). Beside a Submitted sequence every delta restore is SSLM_BUSY,
// whatever its parent and whatever its bytes; pcg_cell_busy's 3.4 is this leg for 'SPX1'.
void Gd4Busy(const Env& e, const World& w) {
	Rig rig(e, 48);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	SslmGpuPrefixHandle* other = Prefix(rig, PrefixTokens(40, 9));  // the origin's length, other rows
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p && other, "GD4 (Busy): the candidates: %s", Name(parent.status));
	if (!parent.p || !other) return;
	std::vector<uint8_t> flipped = w.child_delta;
	flipped.back() ^= 0x01;
	const SubmittedSeq sub = MakeSubmitted(rig);
	CHECK_MSG(sub.ok, "GD4 (Busy): no Submitted sequence");
	if (sub.ok) {
		const uint32_t before = FreePages(rig);
		Refused(RestorePrefix(rig, w.child_delta, parent.p), GS::SSLM_BUSY, "GD4 (Busy): the delta with its parent");
		Refused(RestorePrefix(rig, w.child_delta, nullptr), GS::SSLM_BUSY, "GD4 (Busy): the delta with no parent");
		Refused(RestorePrefix(rig, w.child_delta, other), GS::SSLM_BUSY, "GD4 (Busy): the delta with a wrong parent");
		Refused(RestorePrefix(rig, flipped, parent.p), GS::SSLM_BUSY, "GD4 (Busy): a delta with a bad digest");
		const uint32_t after = FreePages(rig);
		CHECK_MSG(after == before, "GD4 (Busy): a Busy refusal drew pages (%u -> %u)", before, after);
	}
	if (sub.h) CHECK_MSG(Drain(e, sub.h) == GS::SSLM_OK, "GD4 (Busy): the drain");
	// After the drain each is what it was all along: the reader's refusal, the parent refusal, and the restore.
	const uint32_t before = FreePages(rig);
	Refused(RestorePrefix(rig, flipped, parent.p), KV, "GD4 (after the drain): a delta with a bad digest");
	Refused(RestorePrefix(rig, w.child_delta, other), kParentMismatch, "GD4 (after the drain): the delta with a wrong parent");
	const uint32_t after = FreePages(rig);
	CHECK_MSG(after == before, "GD4 (after the drain): a refusal drew pages (%u -> %u)", before, after);
	RestoreAndGrade(e, rig, w.child_delta, parent.p, w.child_full, kChildLen, kParentLen / e.geo.B, nullptr, 0,
	                "GD4 (after the drain)");
}

// ---- GD6: the backend; GD7: assemble --------------------------------------------------------------------------------

void Gd6Gd7(const Env& e, const World& w) {
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD6: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const uint32_t before = FreePages(rig);
	Refused(RestorePrefix(rig, Edit32(w.child_delta, kOffBackend, 0), parent.p), KV, "GD6: a GPU delta edited to backend 0");

	cpu::Model m(e.fx.bytes);
	if (!m.ok) return;
	cpu::Pool pool(m.model, 32);
	if (!pool.pool) return;
	sslm_prefix cp = nullptr, cc = nullptr;
	sslm_status cs = sslm_prefix_begin_budgeted(m.model, &pool.pool, static_cast<int32_t>(w.pt.size()), &cp);
	if (cs == SSLM_OK) {
		pool.Prefix(cp);
		cs = cpu::PrefixPrefillAll(m.model, cp, w.pt);
	}
	if (cs == SSLM_OK) cs = sslm_prefix_freeze(cp);
	if (cs == SSLM_OK) cs = sslm_prefix_begin_from(cp, static_cast<int32_t>(w.ct.size()), &cc);
	if (cs == SSLM_OK) {
		pool.Prefix(cc);
		cs = cpu::PrefixPrefillAll(m.model, cc, w.ct);
	}
	if (cs == SSLM_OK) cs = sslm_prefix_freeze(cc);
	CHECK_MSG(cs == SSLM_OK, "GD6: the CPU twin parent and child: %d", static_cast<int>(cs));
	if (cs != SSLM_OK) return;
	size_t n = 0;
	(void)sslm_prefix_save_delta(cc, nullptr, &n);
	std::vector<uint8_t> cpu_delta(n);
	cs = sslm_prefix_save_delta(cc, cpu_delta.data(), &n);
	CHECK_MSG(cs == SSLM_OK && n == w.child_delta.size(), "GD6: the CPU delta: %d, %zu bytes (the GPU's is %zu)",
	          static_cast<int>(cs), n, w.child_delta.size());
	if (cs != SSLM_OK) return;
	Refused(RestorePrefix(rig, cpu_delta, parent.p), KV, "GD6: a CPU delta given to the GPU restore");
	CHECK_MSG(FreePages(rig) == before, "GD6: a refusal drew pages");
	sslm_prefix out = reinterpret_cast<sslm_prefix>(uintptr_t{1});
	cs = sslm_prefix_restore(m.model, &pool.pool, w.child_delta.data(), w.child_delta.size(), cp, &out, nullptr);
	CHECK_MSG(cs == SSLM_INVALID_ARGUMENT && out == nullptr, "GD6: a GPU delta given to the CPU restore: %d",
	          static_cast<int>(cs));
	if (cs == SSLM_OK && out) sslm_prefix_release(out);

	// GD7: the model-free assemble on the GPU's own blobs.
	size_t need = 0;
	sslm_status as = sslm_prefix_assemble(w.parent_full.data(), w.parent_full.size(), w.child_delta.data(),
	                                      w.child_delta.size(), nullptr, &need);
	CHECK_MSG(as == SSLM_BUFFER_TOO_SMALL && need == w.child_full.size(), "GD7: the size query: %d, %zu bytes (want %zu)",
	          static_cast<int>(as), need, w.child_full.size());
	std::vector<uint8_t> built(need);
	as = sslm_prefix_assemble(w.parent_full.data(), w.parent_full.size(), w.child_delta.data(), w.child_delta.size(),
	                          built.data(), &need);
	CHECK_MSG(as == SSLM_OK && built == w.child_full, "GD7: assemble %d; the output %s the child's full GPU save",
	          static_cast<int>(as), built == w.child_full ? "is" : "is not");
	// The assembled blob restores on the GPU as the child's own full save does.
	const RestoredPrefix r = RestorePrefix(rig, built, parent.p);
	CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == static_cast<uint32_t>(kParentLen / e.geo.B),
	          "GD7: the assembled blob's restore: %s, %u shared", Name(r.status), r.shared);
	// A delta is not a parent: the grandchild's delta on the child's delta is malformed input.
	as = sslm_prefix_assemble(w.child_delta.data(), w.child_delta.size(), w.grand_delta.data(), w.grand_delta.size(),
	                          nullptr, &need);
	CHECK_MSG(as == SSLM_INVALID_ARGUMENT, "GD7: an SPD1 as the parent: %d", static_cast<int>(as));
}

// ---- GD8: the reader's verdicts on a delta ------------------------------------------------------------------------

void Gd8(const Env& e, const World& w) {
	Rig rig(e, 32);
	if (!rig.pool) return;
	const RestoredPrefix parent = RestorePrefix(rig, w.parent_full);
	CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD8: the parent's restore: %s", Name(parent.status));
	if (!parent.p) return;
	const uint32_t before = FreePages(rig);
	const std::vector<uint8_t>& d = w.child_delta;
	auto refuse = [&](const std::vector<uint8_t>& x, GS want, const char* what) {
		Refused(RestorePrefix(rig, x, parent.p), want, std::string("GD8: ") + what);
	};
	refuse(std::vector<uint8_t>(d.begin(), d.begin() + (kDeltaHeader - 1)), KV, "231 bytes");
	refuse(std::vector<uint8_t>(d.begin(), d.end() - 1), KV, "one byte short (the digest)");
	{
		std::vector<uint8_t> x = d;
		x[kDeltaHeader + e.geo.hidden] ^= 0x80;  // a row byte, the digest left standing
		refuse(x, KV, "a row byte changed");
	}
	const Spx1 v = Spx1Parse(d, e.geo);  // the first 184 bytes are SPX1's fields
	refuse(Edit32(d, kOffVendor, v.vendor ^ 0x55u), kProducerMismatch, "another adapter vendor");
	refuse(Edit32(d, kOffDevice, v.device ^ 0x55u), kProducerMismatch, "another adapter device id");
	refuse(Edit32(d, kOffPatch, v.patch + 1), kProducerMismatch, "another engine patch version");
	{
		std::vector<uint8_t> x = d;
		x[kOffModelHash] ^= 0x01;
		Redigest(x);
		refuse(x, GS::SSLM_RESTORE_MODEL_MISMATCH, "another model hash");
	}
	refuse(Edit32(d, kOffKvPrecision, v.kv_precision + 1), KV, "another kv_precision");
	refuse(Edit64(d, kOffOrigin, 0), KV, "origin 0");
	refuse(Edit64(d, kOffOrigin, static_cast<uint64_t>(kChildLen + 1)), KV, "an origin past the length");
	refuse(Edit64(d, kOffLength, static_cast<uint64_t>(kChildLen + 1)), KV, "a length the size does not match");
	refuse(Edit32(d, kOffRuns, static_cast<uint32_t>(Runs(e.geo)) + 1), KV, "another run count");
	refuse(Edit32(d, kOffHeadDim, e.geo.D * 2), KV, "another head_dim");
	refuse(Edit32(d, kOffHidden, static_cast<uint32_t>(e.geo.hidden) + 1), KV, "another hidden_size");
	refuse(Edit32(d, kOffReserved, 1), KV, "a non-zero reserved word");
	// An edited parent rows digest: every field is well formed, so the parent check refuses it. Each of the 32
	// bytes in turn (the digest is compared whole, not by a leading part), a low bit or a high bit by turns.
	static_assert(kOffRuns - kOffParentDigest == 32, "the parent rows digest is the 32 bytes at 184");
	for (size_t i = 0; i < 32; ++i) {
		std::vector<uint8_t> x = d;
		x[kOffParentDigest + i] ^= (i % 2 == 0 ? 0x01 : 0x80);
		Redigest(x);
		Refused(RestorePrefix(rig, x, parent.p), kParentMismatch,
		        "GD8: byte " + std::to_string(i) + " of the parent rows digest edited");
	}
	// Short deltas, each copied to end on the last byte of a committed page with a no-access page after it
	// (GuardedBytes). First the delta cut below its 232-byte header and re-sealed: its digest is right for its
	// size, so the reader is past the digest and must refuse on the size before it reads a field that is not
	// there ("231 bytes" above is a plain cut, which the digest refuses first). Then its first few bytes, too
	// short to hold a digest at all. A reader that goes on reading dies at the guard page.
	static_assert(kHeader == 184 && kDeltaHeader == 232, "the sizes below are SPX1's header, steps into SPD1's, and one short");
	for (const size_t size : {kHeader, size_t{200}, size_t{216}, kDeltaHeader - 1, size_t{1}, size_t{3}, size_t{4}, size_t{27}}) {
		const bool sealed = size >= kHeader;
		std::vector<uint8_t> x(d.begin(), d.begin() + size);
		if (sealed) Redigest(x);
		const std::string what = sealed ? "a " + std::to_string(size) + "-byte delta, re-sealed, ending at a guard page"
		                                : "the first " + std::to_string(size) + " bytes of a delta, ending at a guard page";
		const GuardedBytes g(x);
		CHECK_MSG(g.p != nullptr, "GD8: %s: no guarded copy", what.c_str());
		if (!g.p) continue;
		std::printf("GD8: restoring %s\n", what.c_str());
		std::fflush(stdout);
		RestoredPrefix r;
		{
			const CrashNote note("GD8: the restore of " + what);
			r = RestorePrefixAt(rig, g.p, g.n, parent.p);
		}
		Refused(r, KV, "GD8: " + what);
	}
	const uint32_t after = FreePages(rig);
	CHECK_MSG(after == before, "GD8: a refusal drew pages (%u -> %u)", before, after);
}

// ---- GD17: a schema-bound parent and child (the CPU D12's twin) -------------------------------------------------

// pkv_def carries one schema. A prefix bound to it and a child begun from that prefix: the child's full save
// names the schema and a walk state, its delta is the bytes that save implies, and the delta restored onto the
// restored bound parent is the child again: the same full save (so the binding and the walk state came through
// the delta restore), the same adopter tokens, the same delta.
void Gd17(const Env& e) {
	const SchemaInfo si = Schema(e, 0);
	CHECK_MSG(si.ok && si.hash != 0 && si.state_count > 0, "GD17: the fixture's schema 0: %s, name '%s', %u states",
	          si.ok ? "present" : "ABSENT", si.name.c_str(), si.state_count);
	if (!si.ok) return;
	const int32_t parent_len = 20, own = 24;
	const int64_t L = parent_len + own;
	Rig rig(e, 48);
	if (!rig.pool) return;
	const std::vector<int32_t> pt = PrefixTokens(parent_len, 4), ct = PrefixTokens(own, 5);
	SslmGpuPrefixHandle* parent = Prefix(rig, pt, 0);
	SslmGpuPrefixHandle* child = parent ? Child(rig, parent, ct) : nullptr;
	CHECK_MSG(parent && child, "GD17: the schema-bound parent and its child");
	if (!parent || !child) return;
	const std::vector<uint8_t> full = SavePrefix(e, child), delta = SaveDelta(e, child), pfull = SavePrefix(e, parent);
	const Spx1 v = Spx1Parse(full, e.geo), pv = Spx1Parse(pfull, e.geo);
	CHECK_MSG(pv.schema_hash == si.hash && v.schema_hash == si.hash && v.walk < si.state_count && v.length == L &&
	              v.origin == parent_len,
	          "GD17: the saves name the schema: parent %#llx, child %#llx (want %#llx), the child's walk %u of %u states",
	          static_cast<unsigned long long>(pv.schema_hash), static_cast<unsigned long long>(v.schema_hash),
	          static_cast<unsigned long long>(si.hash), v.walk, si.state_count);
	CHECK_MSG(!delta.empty() && delta == ExpectedDelta(full, e.geo),
	          "GD17: the bound child's delta (%zu bytes) is not the bytes its full save implies", delta.size());
	const std::vector<int32_t> tokens = AdopterTokens(rig, child, L, kDecode, ct.back());
	CHECK_MSG(tokens.size() == static_cast<size_t>(kDecode), "GD17: the bound child's adopter decoded %zu tokens", tokens.size());
	Rig fresh(e, 48);
	if (!fresh.pool) return;
	const RestoredPrefix rp = RestorePrefix(fresh, pfull);
	CHECK_MSG(rp.status == GS::SSLM_OK && rp.p, "GD17: the bound parent's restore: %s", Name(rp.status));
	if (!rp.p) return;
	SslmGpuPrefixHandle* r = RestoreAndGrade(e, fresh, delta, rp.p, full, L, parent_len / e.geo.B, &tokens, ct.back(),
	                                         "GD17 (a schema-bound child's delta)");
	if (r) CHECK_MSG(SaveDelta(e, r) == delta, "GD17: the restored bound child's own delta");
}

}  // namespace

int main(int argc, char** argv) {
	ParseFixtureArgs(argc, argv);
	InstallCrashNote();
	PrintAdapter("pcg_cell_delta");
	{
		Env e;
		const std::string fixture = FixturePath(argc, argv);
		if (e.Open(fixture)) {
			const World w = Build(e);
			if (w.ok) {
				Gd1(e, w);
				Gd2(e, w);
				Gd3(e, w);
				Gd3Direct(e, w);
				Gd3Guard(e, w);
				Gd3Origins(e);
				Gd3Odd(e, w);
				Gd4(e, w, fixture);
				Gd4Busy(e, w);
				Gd5(e, w);
				Gd6Gd7(e, w);
				Gd8(e, w);
				Gd9(e, w);
				Gd11(e, w);
				Gd12(e, w);
				Gd13(e, w);
				Gd16(e, w);
				Gd17(e);
			}
		}
	}
	CheckFloor("pcg_cell_delta", kCheckFloor);
	return FinishSuite("pcg_cell_delta");
}
