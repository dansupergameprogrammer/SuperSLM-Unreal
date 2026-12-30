// SuperSLM 1.20.0 delta prefix saves on the GPU (plan superslm-prefix-delta-1p18 rev 3, §13.3; step S5), the
// allocation-fault build (SUPERSLM_GPU_ALLOC_FAULT_INJECTION): the GPU restore's fault positions on an 'SPD1'
// restore onto its parent (the delta twin of pcg_cell_faults' 5.11), and the count of the pages the restore
// hands to the pool upload. pkv_def: a parent of 40 tokens (3 pages, 2 full), a child of 24 more (L = 64, 4
// pages), so a delta restore shares 2 pages and draws 2 in the parent's pool, and shares 0 and draws 4 in another.
//   GD10 position 1, the share refused (invalid argument, refcount underflow): SSLM_SEQUENCE_KV_BUFFER_MISMATCH,
//        no entry shared when it fires;
//        position 2, the reserve returned before the private pages are mapped: SSLM_GPU_KV_POOL_EXHAUSTED;
//        position 3, after everything is drawn, shared and mapped: SSLM_GPU_ALLOCATION_FAILED, 2 entries shared
//        when it fires;
//        position 4, the pool upload fails (std::bad_alloc in its place): SSLM_GPU_ALLOCATION_FAILED through the
//        upload's own failure path, 2 entries shared when it fires.
//        Positions 2, 3 and 4 also with the parent in another pool of the model (s = 0, as the CPU's rev 2 cell).
//        Each: the out-handle null, 0 shared pages reported, both pools' free counts as before, the parent's
//        pages back once it is released (no shared reference kept), and the same delta restoring onto the same
//        parent afterwards.
//   GD14 "only the drawn pages are uploaded" (§13.2), counted: the regions handed to the pool upload
//        (GpuPrefixRestoreUploadRegionsForTest) equal ceil(L/B) - s for a same-pool restore, a cross-pool restore
//        (s = 0), a child whose rows cross four page boundaries, an empty child, and the zero-draw restore (an
//        empty child at a page-aligned origin: no region at all); the 'SPX1' restore through the same tail, with
//        and without its hint; and a refused restore reaches no upload.
// Page counts are read with sslm_gpu_kv_pool_stats. The cell cannot lose legs silently: its last check is that it
// reached kCheckFloor checks (below). It prints the adapter it ran on at its start (printed only, never checked).
//
// KNOWN UNCOVERED: position 1 cannot fire across pools (nothing is shared, so the share is never attempted). See
// pcg_cell_delta.cpp's header for the rules no cell reaches (save_delta's rest rule, kAdapterUnavailable) and the
// equivalent mutants.
//
// RED AT S5: sslm_gpu_prefix_save_delta is a stub returning SSLM_DEVICE_LOST, so there is no delta.
//
// Run: pcg_cell_delta_faults.exe --fixture-dir=DIR (pkv_def).
#include "pcg_helpers.h"

using namespace pcg;

#if !defined(SUPERSLM_GPU_ALLOC_FAULT_INJECTION)
#error "pcg_cell_delta_faults is built in the allocation-fault configuration"
#endif

namespace {

constexpr int64_t kParentLen = 40, kChildLen = 64, kLongLen = 110;
constexpr uint32_t kNoUpload = 0xFFFFFFFFu;

// The `checks=` total this cell prints when every leg runs (pkv_def; it depends on the fixture and on nothing of
// the adapter). main's last check is that the cell reached it, so a leg that stops running turns the cell red.
// Raise it to the new total whenever a leg or a check is added; lower it only with the leg it paid for.
constexpr int kCheckFloor = 245;

uint32_t FreePages(const Rig& rig) {
	SslmGpuKvPoolStats s{};
	s.struct_size = sizeof(s);
	const GS st = sslm_gpu_kv_pool_stats(rig.pool, &s);
	CHECK_MSG(st == GS::SSLM_OK, "sslm_gpu_kv_pool_stats: %s", Name(st));
	return s.free_pages;
}

// Written into a buffer of exactly the queried size that ends at a guard page (GuardedBytes, pcg_helpers.h): a
// byte written past the size is an access violation at the write, named by the crash note.
std::vector<uint8_t> SaveDelta(const Env& e, const SslmGpuPrefixHandle* p) {
	size_t need = 0;
	const GS q = sslm_gpu_prefix_save_delta(e.ctx, p, nullptr, &need);
	std::vector<uint8_t> blob;
	GS st = q;
	if (q == GS::SSLM_OUTPUT_BUFFER_TOO_SMALL && need > 0) {
		GuardedBytes g(need);
		size_t n = need;
		if (g.p) {
			const CrashNote note("sslm_gpu_prefix_save_delta into a " + std::to_string(need) +
			                     "-byte buffer ending at a guard page");
			st = sslm_gpu_prefix_save_delta(e.ctx, p, g.p, &n);
		} else {
			st = GS::SSLM_DEVICE_LOST;  // no guarded buffer: the check below fails
		}
		CHECK_MSG(g.p && (st != GS::SSLM_OK || n == need), "sslm_gpu_prefix_save_delta wrote %zu bytes of %zu (guarded buffer %s)",
		          n, need, g.p ? "ok" : "not allocated");
		blob = g.Bytes();
	}
	CHECK_MSG(st == GS::SSLM_OK, "sslm_gpu_prefix_save_delta: size query %s (size %zu), save %s", Name(q), need, Name(st));
	if (st != GS::SSLM_OK) blob.clear();
	return blob;
}

// Releases a prefix the rig tracks, now (looked up, so a restore that wrongly succeeded stays tracked behind it).
void Drop(Rig& rig, SslmGpuPrefixHandle* p) {
	for (auto it = rig.prefixes.begin(); it != rig.prefixes.end(); ++it) {
		if (*it == p) {
			rig.prefixes.erase(it);
			break;
		}
	}
	CHECK(sslm_gpu_prefix_release(rig.ctx, p) == GS::SSLM_OK);
}

// A frozen child of the frozen `parent` (begin_from, `ext` tokens), tracked by the rig.
SslmGpuPrefixHandle* Child(const Env& e, Rig& rig, SslmGpuPrefixHandle* parent, const std::vector<int32_t>& ext,
                           const char* what) {
	SslmGpuPrefixHandle* k = nullptr;
	GS st = sslm_gpu_prefix_begin_from(e.ctx, parent, ext.empty() ? 1 : static_cast<int32_t>(ext.size()), &k);
	if (st == GS::SSLM_OK && !ext.empty()) st = PrefixPrefillAll(e.ctx, k, ext, 0, e.full_budget);
	if (st == GS::SSLM_OK) st = sslm_gpu_prefix_freeze(e.ctx, k);
	CHECK_MSG(st == GS::SSLM_OK, "%s: %s", what, Name(st));
	if (st != GS::SSLM_OK) {
		if (Real(k)) sslm_gpu_prefix_release(e.ctx, k);
		return nullptr;
	}
	return rig.Prefix(k);
}

// The saves both cells read: the parent, its child, its long child (L = 110), its empty child, and the child's
// empty child (origin == L == 64, page aligned).
struct Saves {
	std::vector<uint8_t> parent_full, child_full, child_delta, long_full, long_delta, empty_full, empty_delta, empty2_full,
	    empty2_delta;
	bool ok = false;
};

Saves Build(const Env& e) {
	Saves v;
	const std::vector<int32_t> pt = PrefixTokens(40, 3), ct = PrefixTokens(24, 5), lt = PrefixTokens(70, 7);
	Rig src(e, 32);
	if (!src.pool) return v;
	SslmGpuPrefixHandle* parent = Prefix(src, pt);
	if (!parent) return v;
	SslmGpuPrefixHandle* k = Child(e, src, parent, ct, "the child");
	SslmGpuPrefixHandle* longc = Child(e, src, parent, lt, "the long child");
	SslmGpuPrefixHandle* empty = Child(e, src, parent, {}, "the empty child");
	SslmGpuPrefixHandle* empty2 = k ? Child(e, src, k, {}, "the empty child of the child") : nullptr;
	if (!k || !longc || !empty || !empty2) return v;
	v.parent_full = SavePrefix(e, parent);
	v.child_full = SavePrefix(e, k);
	v.long_full = SavePrefix(e, longc);
	v.empty_full = SavePrefix(e, empty);
	v.empty2_full = SavePrefix(e, empty2);
	v.child_delta = SaveDelta(e, k);
	v.long_delta = SaveDelta(e, longc);
	v.empty_delta = SaveDelta(e, empty);
	v.empty2_delta = SaveDelta(e, empty2);
	v.ok = !v.parent_full.empty() && !v.child_full.empty() && !v.long_full.empty() && !v.empty_full.empty() &&
	       !v.empty2_full.empty() && !v.child_delta.empty() && !v.long_delta.empty() && !v.empty_delta.empty() &&
	       !v.empty2_delta.empty();
	CHECK_MSG(v.ok, "the cells' saves");
	return v;
}

struct Case {
	const char* what;
	int position;
	int share_refusal;
	bool cross;  // the parent in another pool of the model: nothing shared
	GS want;
};

void Gd10(const Env& e, const Saves& v) {
	const uint32_t s = static_cast<uint32_t>(kParentLen / e.geo.B);
	const uint32_t pool_pages = 16;
	const uint32_t parent_pages = static_cast<uint32_t>(e.geo.PrefixPages(kParentLen));
	const Case cases[] = {
	    {"the share refused (invalid argument)", 1, 2, false, GS::SSLM_SEQUENCE_KV_BUFFER_MISMATCH},
	    {"the share refused (refcount underflow)", 1, 3, false, GS::SSLM_SEQUENCE_KV_BUFFER_MISMATCH},
	    {"the reserve returned before the map", 2, 0, false, GS::SSLM_GPU_KV_POOL_EXHAUSTED},
	    {"a failure once everything is mapped", 3, 0, false, GS::SSLM_GPU_ALLOCATION_FAILED},
	    {"the pool upload fails", 4, 0, false, GS::SSLM_GPU_ALLOCATION_FAILED},
	    {"the reserve returned before the map, the parent in another pool", 2, 0, true, GS::SSLM_GPU_KV_POOL_EXHAUSTED},
	    {"a failure once everything is mapped, the parent in another pool", 3, 0, true, GS::SSLM_GPU_ALLOCATION_FAILED},
	    {"the pool upload fails, the parent in another pool", 4, 0, true, GS::SSLM_GPU_ALLOCATION_FAILED},
	};
	for (const Case& c : cases) {
		// `home` holds the parent; the restore goes into `home`, or into `away` for a cross-pool case. `away` is
		// declared second, so its prefixes are released before the parent's pool goes.
		Rig home(e, pool_pages);
		Rig away(e, pool_pages);
		if (!home.pool || !away.pool) return;
		Rig& into = c.cross ? away : home;
		const uint32_t want_shared = c.cross ? 0u : s;
		const uint32_t want_shared_at_fire = c.position == 1 ? 0u : want_shared;
		const RestoredPrefix parent = RestorePrefix(home, v.parent_full);
		CHECK_MSG(parent.status == GS::SSLM_OK && parent.p, "GD10 %s: the parent's restore: %s", c.what, Name(parent.status));
		if (!parent.p) continue;
		const uint32_t home_before = FreePages(home), away_before = FreePages(away);
		CHECK_MSG(home_before == pool_pages - parent_pages && away_before == pool_pages,
		          "GD10 %s: %u and %u pages free with the parent alone", c.what, home_before, away_before);
		ArmGpuPrefixRestoreFaultForTest(c.position, c.share_refusal);
		const RestoredPrefix r = RestorePrefix(into, v.child_delta, parent.p);
		uint32_t shared_at = 99;
		const bool fired = GpuPrefixRestoreFaultFiredForTest(&shared_at);
		ArmGpuPrefixRestoreFaultForTest(0, 0);
		CHECK_MSG(fired && shared_at == want_shared_at_fire, "GD10 %s: fired %d, shared entries at the fault %u (want %u)",
		          c.what, fired ? 1 : 0, shared_at, want_shared_at_fire);
		Refused(r, c.want, std::string("GD10 ") + c.what);
		const uint32_t home_after = FreePages(home), away_after = FreePages(away);
		CHECK_MSG(home_after == home_before && away_after == away_before,
		          "GD10 %s: free pages %u and %u after the refusal (want %u and %u)", c.what, home_after, away_after, home_before,
		          away_before);
		// The same delta restores onto the same parent afterwards, and saves to the child's bytes.
		const RestoredPrefix ok = RestorePrefix(into, v.child_delta, parent.p);
		CHECK_MSG(ok.status == GS::SSLM_OK && ok.p && ok.shared == want_shared,
		          "GD10 %s: the restore after the fault: %s, %u shared", c.what, Name(ok.status), ok.shared);
		if (ok.p) {
			CHECK_MSG(SavePrefix(e, ok.p) == v.child_full, "GD10 %s: the restore after the fault saves other bytes", c.what);
			Drop(into, ok.p);
		}
		// No shared reference and no drawn page kept by the refused restore: the parent's release returns every
		// page of its pool, and the other pool is whole.
		Drop(home, parent.p);
		const uint32_t home_whole = FreePages(home), away_whole = FreePages(away);
		CHECK_MSG(home_whole == pool_pages && away_whole == pool_pages,
		          "GD10 %s: %u and %u of %u pages free once the parent is released", c.what, home_whole, away_whole, pool_pages);
	}
}

// ---- GD14: the upload covers exactly the drawn pages ---------------------------------------------------------------

// Restores `blob` onto `parent` into `into` and checks the status, the shared count, the draw (by the free count)
// and the number of regions handed to the pool upload: ceil(L/B) - s.
SslmGpuPrefixHandle* RestoreAndCount(const Env& e, Rig& into, const std::vector<uint8_t>& blob, SslmGpuPrefixHandle* parent,
                                     const std::vector<uint8_t>& full, int64_t L, uint32_t want_shared, const char* what) {
	const uint32_t want_drawn = static_cast<uint32_t>(e.geo.PrefixPages(L)) - want_shared;
	const uint32_t before = FreePages(into);
	ArmGpuPrefixRestoreFaultForTest(0, 0);  // disarmed; resets the upload count
	CHECK_MSG(GpuPrefixRestoreUploadRegionsForTest() == kNoUpload, "GD14 %s: the upload count did not reset", what);
	const RestoredPrefix r = RestorePrefix(into, blob, parent);
	const uint32_t uploaded = GpuPrefixRestoreUploadRegionsForTest();
	CHECK_MSG(r.status == GS::SSLM_OK && r.p && r.shared == want_shared, "GD14 %s: restore %s, %u shared (want %u)", what,
	          Name(r.status), r.shared, want_shared);
	if (!r.p) return nullptr;
	const uint32_t after = FreePages(into);
	CHECK_MSG(before - after == want_drawn, "GD14 %s: free pages %u -> %u (want %u drawn)", what, before, after, want_drawn);
	CHECK_MSG(uploaded == want_drawn, "GD14 %s: %u pages handed to the pool upload (want ceil(L/B) - s = %u)", what, uploaded,
	          want_drawn);
	CHECK_MSG(SavePrefix(e, r.p) == full, "GD14 %s: the restored prefix's full save", what);
	return r.p;
}

void Gd14(const Env& e, const Saves& v) {
	const uint32_t s = static_cast<uint32_t>(kParentLen / e.geo.B);            // 2
	const uint32_t child_pages = static_cast<uint32_t>(e.geo.PrefixPages(kChildLen));  // 4
	CHECK_MSG(e.geo.B == 16 && s == 2 && child_pages == 4 && kChildLen % e.geo.B == 0, "GD14: pkv_def's B is %lld (want 16)",
	          static_cast<long long>(e.geo.B));
	Rig home(e, 48);
	Rig away(e, 16);
	if (!home.pool || !away.pool) return;
	// 'SPX1' through the same tail: a root blob uploads every page; a nested blob with its hint, only the drawn.
	SslmGpuPrefixHandle* parent = RestoreAndCount(e, home, v.parent_full, nullptr, v.parent_full, kParentLen, 0, "the parent's SPX1");
	if (!parent) return;
	RestoreAndCount(e, home, v.child_full, parent, v.child_full, kChildLen, s, "the child's SPX1 with its hint");
	RestoreAndCount(e, home, v.child_full, nullptr, v.child_full, kChildLen, 0, "the child's SPX1 without a hint");
	// 'SPD1'.
	SslmGpuPrefixHandle* child = RestoreAndCount(e, home, v.child_delta, parent, v.child_full, kChildLen, s, "same pool");
	RestoreAndCount(e, away, v.child_delta, parent, v.child_full, kChildLen, 0, "another pool");
	RestoreAndCount(e, home, v.long_delta, parent, v.long_full, kLongLen, s, "a child crossing four page boundaries");
	RestoreAndCount(e, home, v.empty_delta, parent, v.empty_full, kParentLen, s, "an empty child");
	if (child) RestoreAndCount(e, home, v.empty2_delta, child, v.empty2_full, kChildLen, child_pages, "the zero draw");
	// A refused restore (no parent) reaches no upload.
	ArmGpuPrefixRestoreFaultForTest(0, 0);
	Refused(RestorePrefix(home, v.child_delta, nullptr), static_cast<GS>(34), "GD14: a delta with no parent");
	CHECK_MSG(GpuPrefixRestoreUploadRegionsForTest() == kNoUpload, "GD14: a refused restore reached the pool upload (%u regions)",
	          GpuPrefixRestoreUploadRegionsForTest());
}

}  // namespace

int main(int argc, char** argv) {
	ParseFixtureArgs(argc, argv);
	InstallCrashNote();
	PrintAdapter("pcg_cell_delta_faults");
	{
		Env e;
		if (e.Open(FixturePath(argc, argv))) {
			const Saves v = Build(e);
			if (v.ok) {
				Gd10(e, v);
				Gd14(e, v);
			}
		}
	}
	CheckFloor("pcg_cell_delta_faults", kCheckFloor);
	return FinishSuite("pcg_cell_delta_faults");
}
