// SuperSLM 1.20.0, the base origin record on the GPU (plan superslm-1p20-adapter-base-origin §3, the GPU legs of
// T2, T5 and T6): through sslm_gpu_model_map and sslm_gpu_adapter_map, on the generated paged-KV fixture pkv_def
// and the synthetic rank-1 adapter of g1e_cpu_twin.h.
//
//   BO-T2  A' = A with a BaseOrigin section listing A's integrity hash maps on the GPU; the adapter converted
//          against A maps on A'; a decode with it bound gives the same tokens on A' as on A (and as the CPU's on
//          A), and other tokens than the unadapted decode. A two-ancestor record and every position of a 16-long
//          record are accepted too.
//   BO-T5  refusals at sslm_gpu_adapter_map (SSLM_ADAPTER_BASE_HASH_MISMATCH, a null handle): a record that does
//          not list the adapter's hash; no record and another hash; the all-zero hash against a record that does
//          not list it; a hash one bit from the listed one; a record carried by the adapter instead of the base.
//          The record is the model handle's own copy, taken at the map: two models mapped at once with different
//          records each answer from their own, and a handle answers the same after the caller's view object is
//          loaded with another file.
//   BO-T6  malformed records are refused at sslm_gpu_model_map (a null handle), each alone. An adapter that
//          carries a malformed record is SSLM_DEVICE_LOST whatever base hash it names.
//   BO-T7  the identity of a save is still the file's own hash (the plan's T7, which it lists for the CPU; the GPU
//          keeps its own copy of the model hash, so the leg is run here too): a sequence save and a prefix save
//          made on A are refused on A' with SSLM_RESTORE_MODEL_MISMATCH, and the other way round, and each
//          restores on the model that made it. The sequence save runs through both restore verbs: a pooled
//          sequence through sslm_gpu_seq_restore_into_pool, a dedicated one through sslm_gpu_seq_restore.
//
// The derived files are built by tests/support/base_origin_fixture.h, not by the engine or the attach tools.
// The GPU map takes a parsed view (SslmModel::Load), so each leg first requires the view to load: the container
// accepts the section type, and the record itself is parsed at the map.
//
// RED BEFORE THE ENGINE CHANGE: SslmModel::Load refuses every derived file (section type 44 is unknown), so each
// leg fails at its view. Run: pcg_cell_base_origin.exe --fixture-dir=DIR
#include "pcg_helpers.h"
#include "g1e_cpu_twin.h"
#include "support/base_origin_fixture.h"

using namespace pcg;
namespace bo = base_origin_fixture;

namespace {

// The cell's check total when every leg runs (CheckFloor's own check included).
constexpr int kCheckFloor = 457;

std::string Ids(const std::vector<int32_t>& t) {
	std::string s;
	for (int32_t v : t) s += (s.empty() ? "" : " ") + std::to_string(v);
	return s;
}

// A model built in the cell: its bytes, the view over them, and the GPU handle.
struct GModel {
	std::vector<uint8_t> bytes;
	superslm::SslmModelView view{};
	bool loaded = false;
	SslmGpuContext* ctx = nullptr;
	SslmGpuModelHandle* h = nullptr;
	GS status = GS::SSLM_DEVICE_LOST;
	SslmGpuModelHandle* raw = OutSentinel<SslmGpuModelHandle>();
	GModel(const Env& e, std::vector<uint8_t> b, const char* what, bool expect_map = true) : bytes(std::move(b)), ctx(e.ctx) {
		CHECK_MSG(!bytes.empty(), "%s: the derived artifact did not build", what);
		if (bytes.empty()) return;
		std::string err;
		loaded = superslm::SslmModel::Load(bytes.data(), bytes.size(), view, &err) == superslm::SslmModelStatus::Ok;
		CHECK_MSG(loaded, "%s: the file does not load as a model view (%s); the leg needs the view", what, err.c_str());
		if (!loaded) return;
		status = sslm_gpu_model_map(ctx, &view, GpuResidencyConfig{}, &raw);
		if (status == GS::SSLM_OK && Real(raw)) h = raw;
		if (expect_map) CHECK_MSG(h != nullptr, "%s: sslm_gpu_model_map: %s", what, StatusName(status));
	}
	GModel(const GModel&) = delete;
	GModel& operator=(const GModel&) = delete;
	~GModel() {
		if (h) CHECK_MSG(sslm_gpu_model_unmap(ctx, h) == GS::SSLM_OK, "a derived model did not unmap");
	}
	bo::Hash hash() const { return bo::IntegrityHash(bytes); }
};

// sslm_gpu_adapter_map of `bytes` on `model`; the handle is unmapped at scope end.
struct GAdapter {
	std::vector<uint8_t> bytes;
	superslm::SslmModelView view{};
	SslmGpuContext* ctx = nullptr;
	SslmGpuAdapterHandle* h = nullptr;
	GS status = GS::SSLM_DEVICE_LOST;
	bool null_out = false;
	GAdapter(const Env& e, SslmGpuModelHandle* model, std::vector<uint8_t> b, const char* what) : bytes(std::move(b)), ctx(e.ctx) {
		CHECK_MSG(!bytes.empty(), "%s: the adapter artifact did not build", what);
		if (bytes.empty() || !model) return;
		std::string err;
		const bool loaded = superslm::SslmModel::Load(bytes.data(), bytes.size(), view, &err) == superslm::SslmModelStatus::Ok;
		CHECK_MSG(loaded, "%s: the adapter does not load as a view (%s)", what, err.c_str());
		if (!loaded) return;
		SslmGpuAdapterHandle* raw = OutSentinel<SslmGpuAdapterHandle>();
		status = sslm_gpu_adapter_map(ctx, model, &view, &raw);
		null_out = raw == nullptr;
		if (status == GS::SSLM_OK && Real(raw)) h = raw;
	}
	GAdapter(const GAdapter&) = delete;
	GAdapter& operator=(const GAdapter&) = delete;
	~GAdapter() {
		if (h) CHECK_MSG(sslm_gpu_adapter_unmap(ctx, h) == GS::SSLM_OK, "an adapter did not unmap");
	}
};

void Maps(const Env& e, SslmGpuModelHandle* model, const std::vector<uint8_t>& adapter, const std::string& what) {
	if (!model) return;
	GAdapter a(e, model, adapter, what.c_str());
	CHECK_MSG(a.status == GS::SSLM_OK && a.h, "%s: expected SSLM_OK, got %s", what.c_str(), StatusName(a.status));
}
void Refused(const Env& e, SslmGpuModelHandle* model, const std::vector<uint8_t>& adapter, const std::string& what) {
	if (!model) return;
	GAdapter a(e, model, adapter, what.c_str());
	CHECK_MSG(a.status == GS::SSLM_ADAPTER_BASE_HASH_MISMATCH && a.null_out,
	          "%s: expected SSLM_ADAPTER_BASE_HASH_MISMATCH and a null handle, got %s%s", what.c_str(), StatusName(a.status),
	          a.null_out ? "" : " and a handle (or an untouched out-parameter)");
}

// 24 greedy tokens after a 65-token prompt on `model`, with `adapter` bound from the start (or none).
std::vector<int32_t> GpuTokens(const Env& e, SslmGpuModelHandle* model, SslmGpuAdapterHandle* adapter) {
	std::vector<int32_t> out;
	Rig rig(e, 64, e.ctx, model);
	if (!rig.pool) return out;
	GSeq s = rig.Budgeted(120);
	if (!s.h) return out;
	if (adapter) CHECK(sslm_gpu_seq_bind_adapter(e.ctx, s.h, adapter) == GS::SSLM_OK);
	CHECK(Prefill(e, s, PrefixTokens(65)) == GS::SSLM_OK);
	out = DecodeN(e, s, 24);
	if (adapter) CHECK(sslm_gpu_seq_bind_adapter(e.ctx, s.h, nullptr) == GS::SSLM_OK);
	return out;
}
std::vector<int32_t> CpuTokens(cpu::Model& cm, sslm_adapter adapter) {
	std::vector<int32_t> out;
	cpu::Pool pool(cm.model, 64);
	sslm_seq s = nullptr;
	if (!pool.pool || sslm_seq_create_budgeted(cm.model, &pool.pool, 120, &s) != SSLM_OK || !pool.Seq(s)) return out;
	if (adapter) CHECK(sslm_seq_set_adapter(s, adapter) == SSLM_OK);
	CHECK(cpu::PrefillAll(cm.model, s, PrefixTokens(65)) == SSLM_OK);
	return cpu::DecodeN(cm.model, s, 24);
}

void T2(const Env& e, const std::vector<uint8_t>& adapter) {
	const bo::Hash hA = bo::IntegrityHash(e.fx.bytes);
	GModel a1(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA}), "BO-T2 A' (record [A])");
	if (!a1.h) return;
	CHECK_MSG(a1.hash() != hA, "BO-T2: construction: A' has A's integrity hash");
	{
		GAdapter on_a(e, e.model(), adapter, "BO-T2 the adapter on A"), on_a1(e, a1.h, adapter, "BO-T2 the adapter on A'");
		CHECK_MSG(on_a.status == GS::SSLM_OK && on_a.h, "BO-T2: the adapter on A: %s", StatusName(on_a.status));
		CHECK_MSG(on_a1.status == GS::SSLM_OK && on_a1.h, "BO-T2: the adapter converted against A on A' (record [A]): %s",
		          StatusName(on_a1.status));
		if (on_a.h && on_a1.h) {
			const auto plain_a = GpuTokens(e, e.model(), nullptr), plain_a1 = GpuTokens(e, a1.h, nullptr);
			const auto bound_a = GpuTokens(e, e.model(), on_a.h), bound_a1 = GpuTokens(e, a1.h, on_a1.h);
			CHECK_MSG(plain_a.size() == 24 && plain_a == plain_a1, "BO-T2: the record changed the unadapted tokens: A [%s], A' [%s]",
			          Ids(plain_a).c_str(), Ids(plain_a1).c_str());
			CHECK_MSG(bound_a.size() == 24 && bound_a == bound_a1, "BO-T2: the adapter-bound tokens differ: A [%s], A' [%s]",
			          Ids(bound_a).c_str(), Ids(bound_a1).c_str());
			CHECK_MSG(bound_a != plain_a, "BO-T2: construction: the adapter does not change the tokens, so the leg shows nothing");
			// The CPU on A' with the same adapter bytes gives the GPU's tokens.
			cpu::Model cm(a1.bytes);
			if (cm.ok) {
				cpu::Aligned abuf(adapter.size());
				std::memcpy(abuf.p, adapter.data(), adapter.size());
				sslm_adapter ca = nullptr;
				CHECK_MSG(sslm_adapter_map(abuf.p, adapter.size(), cm.model, &ca) == SSLM_OK && ca, "BO-T2: the adapter on the CPU's A'");
				if (ca) {
					const auto cpu_bound = CpuTokens(cm, ca);
					CHECK_MSG(cpu_bound == bound_a1, "BO-T2: adapter-bound tokens on A': GPU [%s], CPU [%s]", Ids(bound_a1).c_str(),
					          Ids(cpu_bound).c_str());
					sslm_adapter_release(ca);
				}
			}
		}
	}
	Maps(e, a1.h, bo::AdapterAgainst(adapter, a1.hash()), "BO-T2: an adapter naming A' on A'");
	Refused(e, e.model(), bo::AdapterAgainst(adapter, a1.hash()), "BO-T2: an adapter naming A' on A");
	// Two ancestors (the plan's T3), and every position of 2-, 3- and 16-long records.
	{
		GModel a2(e, bo::WithOrigin(a1.bytes, std::vector<bo::Hash>{hA, a1.hash()}), "BO-T2 A'' (record [A, A'])");
		Maps(e, a2.h, adapter, "BO-T2: the adapter naming A on A''");
		Maps(e, a2.h, bo::AdapterAgainst(adapter, a1.hash()), "BO-T2: the adapter naming A' on A''");
		Refused(e, a2.h, bo::AdapterAgainst(adapter, bo::FakeHash(3)), "BO-T2: an adapter naming a file A'' does not list");
	}
	for (int n : {2, 3, 16}) {
		for (int at = 0; at < n; ++at) {
			if (n == 16 && at != 0 && at != 7 && at != 15) continue;  // the CPU cell AO3 runs all sixteen
			std::vector<bo::Hash> list;
			for (int i = 0; i < n; ++i) list.push_back(i == at ? hA : bo::FakeHash(uint32_t(1000 + n * 32 + i)));
			const std::string tag = "BO-T2 record of " + std::to_string(n) + ", A at " + std::to_string(at);
			GModel d(e, bo::WithOrigin(e.fx.bytes, list), tag.c_str());
			Maps(e, d.h, adapter, tag);
			if (at == 0) {
				Maps(e, d.h, bo::AdapterAgainst(adapter, list.back()), tag + ": the last entry");
				Refused(e, d.h, bo::AdapterAgainst(adapter, bo::FakeHash(4)), tag + ": a hash not in the list");
			}
		}
	}
}

void T5(const Env& e, const std::vector<uint8_t>& adapter) {
	const bo::Hash hA = bo::IntegrityHash(e.fx.bytes);
	{
		GModel other(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{bo::FakeHash(11), bo::FakeHash(12)}), "BO-T5 record [X, Y]");
		Refused(e, other.h, adapter, "BO-T5: a record [X, Y] and an adapter naming A");
		Refused(e, other.h, bo::AdapterAgainst(adapter, bo::Hash{}), "BO-T5: a record [X, Y] and an adapter naming the all-zero hash");
		Maps(e, other.h, bo::AdapterAgainst(adapter, bo::FakeHash(12)), "BO-T5: control: the adapter naming Y on the record [X, Y]");
	}
	Refused(e, e.model(), bo::AdapterAgainst(adapter, bo::FakeHash(14)), "BO-T5: no record, an adapter naming another file");
	Refused(e, e.model(), bo::AdapterAgainst(adapter, bo::Hash{}), "BO-T5: no record, an adapter naming the all-zero hash");
	Maps(e, e.model(), adapter, "BO-T5: control: the adapter on A");
	{
		GModel one(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA}), "BO-T5 record [A]");
		for (size_t byte : {size_t{0}, size_t{31}}) {
			bo::Hash flipped = hA;
			flipped[byte] ^= 0x80;
			Refused(e, one.h, bo::AdapterAgainst(adapter, flipped), "BO-T5: a hash one bit from the listed one (byte " + std::to_string(byte) + ")");
		}
		Refused(e, one.h, bo::AdapterAgainst(adapter, bo::Hash{}), "BO-T5: a record [A] and an adapter naming the all-zero hash");
		const std::vector<uint8_t> stray = bo::AdapterAgainst(adapter, bo::FakeHash(13));
		Refused(e, one.h, bo::WithOrigin(stray, std::vector<bo::Hash>{hA, one.hash()}),
		        "BO-T5: an adapter naming X whose own record lists the base and its ancestor");
		Refused(e, e.model(), bo::WithOrigin(stray, std::vector<bo::Hash>{hA}), "BO-T5: the same adapter on A (no record on the base)");
	}
	// The record lives on the model handle. Two files of the same weights mapped at once with different records:
	// each handle answers from its own, and A's handle (no record) from neither.
	const bo::Hash hX = bo::FakeHash(51);
	{
		GModel d1(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA}), "BO-T5 d1, record [A]");
		GModel d2(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hX}), "BO-T5 d2, record [X], mapped after d1");
		Maps(e, d1.h, adapter, "BO-T5: the adapter naming A on d1 [A] while d2 [X] is mapped");
		Refused(e, d1.h, bo::AdapterAgainst(adapter, hX), "BO-T5: the adapter naming X on d1 [A] while d2 [X] is mapped");
		Refused(e, d2.h, adapter, "BO-T5: the adapter naming A on d2 [X] while d1 [A] is mapped");
		Maps(e, d2.h, bo::AdapterAgainst(adapter, hX), "BO-T5: the adapter naming X on d2 [X]");
		Refused(e, e.model(), bo::AdapterAgainst(adapter, hX), "BO-T5: the adapter naming X on A (no record) while d2 [X] is mapped");
	}
	// The handle's copy is taken at sslm_gpu_model_map: the record is not read again through the caller's view.
	// The view object is loaded with another file after the map (the same weights, record [X]); the handle still
	// answers for the file it mapped. Overwriting the caller's file bytes would show nothing here, because a
	// loaded view owns a copy of the file.
	{
		const std::vector<uint8_t> with_a = bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA});
		const std::vector<uint8_t> with_x = bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hX});
		superslm::SslmModelView view{};
		std::string err;
		SslmGpuModelHandle* h = OutSentinel<SslmGpuModelHandle>();
		const bool loaded = superslm::SslmModel::Load(with_a.data(), with_a.size(), view, &err) == superslm::SslmModelStatus::Ok;
		const bool mapped = loaded && sslm_gpu_model_map(e.ctx, &view, GpuResidencyConfig{}, &h) == GS::SSLM_OK && Real(h);
		CHECK_MSG(mapped, "BO-T5: construction: the model with record [A] did not map (%s)", err.c_str());
		if (mapped) {
			const bool reloaded = superslm::SslmModel::Load(with_x.data(), with_x.size(), view, &err) == superslm::SslmModelStatus::Ok;
			CHECK_MSG(reloaded, "BO-T5: construction: the caller's view did not load the second file (%s)", err.c_str());
			Maps(e, h, adapter, "BO-T5: the adapter naming A after the caller's view was loaded with a file of record [X]");
			Refused(e, h, bo::AdapterAgainst(adapter, hX), "BO-T5: the adapter naming X after the caller's view was loaded with a file of record [X]");
			CHECK_MSG(sslm_gpu_model_unmap(e.ctx, h) == GS::SSLM_OK, "BO-T5: the model did not unmap");
		}
	}
}

void T6(const Env& e, const std::vector<uint8_t>& adapter) {
	const bo::Hash hA = bo::IntegrityHash(e.fx.bytes);
	{
		std::vector<bo::Hash> sixteen{hA};
		for (uint32_t i = 1; i < 16; ++i) sixteen.push_back(bo::FakeHash(100 + i));
		GModel good(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA}), "BO-T6 control: record [A]");
		GModel full(e, bo::WithOrigin(e.fx.bytes, sixteen), "BO-T6 control: a 16-long record");
	}
	for (const bo::Malformed& m : bo::MalformedRecords(hA)) {
		const std::string what = std::string("BO-T6 a record with ") + m.name;
		GModel d(e, bo::WithOrigin(e.fx.bytes, m.payload), what.c_str(), false);
		if (!d.loaded) continue;
		CHECK_MSG(d.status != GS::SSLM_OK && d.raw == nullptr, "%s: mapped on the GPU, or left a handle (%s)", what.c_str(),
		          StatusName(d.status));
		CHECK_MSG(d.status == GS::SSLM_DEVICE_LOST, "%s: expected SSLM_DEVICE_LOST (the GPU map's malformed-artifact status), got %s",
		          what.c_str(), StatusName(d.status));
	}
	// An adapter artifact carrying a malformed record is a malformed artifact (not a base mismatch, not a map).
	Maps(e, e.model(), bo::WithOrigin(adapter, std::vector<bo::Hash>{bo::FakeHash(22)}), "BO-T6: an adapter carrying a well-formed record");
	for (const bo::Malformed& m : bo::MalformedRecords(hA)) {
		const std::string what = std::string("BO-T6 an adapter carrying a record with ") + m.name;
		GAdapter bad(e, e.model(), bo::WithOrigin(adapter, m.payload), what.c_str());
		CHECK_MSG(bad.status == GS::SSLM_DEVICE_LOST && bad.null_out, "%s: expected SSLM_DEVICE_LOST and a null handle, got %s",
		          what.c_str(), StatusName(bad.status));
	}
	// The order is part of the contract: the adapter's own record is checked first, so an adapter that carries a
	// malformed record and names another file is a malformed artifact, not a base mismatch.
	{
		const std::vector<uint8_t> stray = bo::AdapterAgainst(adapter, bo::FakeHash(53));
		Refused(e, e.model(), stray, "BO-T6: control: the adapter naming another file, without a record");
		GAdapter bad(e, e.model(), bo::WithOrigin(stray, bo::OriginPayload({hA, hA})),
		             "BO-T6 an adapter naming another file and carrying a malformed record");
		CHECK_MSG(bad.status == GS::SSLM_DEVICE_LOST && bad.null_out, "BO-T6: an adapter naming another file and carrying a malformed "
		          "record: expected SSLM_DEVICE_LOST and a null handle, got %s", StatusName(bad.status));
	}
}

void T7(const Env& e) {
	const bo::Hash hA = bo::IntegrityHash(e.fx.bytes);
	GModel a1(e, bo::WithOrigin(e.fx.bytes, std::vector<bo::Hash>{hA}), "BO-T7 A' (record [A])");
	if (!a1.h) return;
	struct Made {
		std::vector<uint8_t> seq, prefix;
	};
	auto make = [&](SslmGpuModelHandle* model, const char* on) {
		Made m;
		Rig rig(e, 64, e.ctx, model);
		if (!rig.pool) return m;
		GSeq s = rig.Budgeted(120);
		if (s.h && Prefill(e, s, PrefixTokens(65)) == GS::SSLM_OK) {
			DecodeN(e, s, 3);
			m.seq = Save(e, s.h);
		}
		SslmGpuPrefixHandle* p = BudgetPrefix(rig, PrefixTokens(65));
		if (p) m.prefix = SavePrefix(e, p);
		CHECK_MSG(!m.seq.empty() && !m.prefix.empty(), "BO-T7: construction: no sequence or prefix save on %s", on);
		return m;
	};
	auto restore = [&](SslmGpuModelHandle* model, const Made& m, GS want, const std::string& what) {
		if (m.seq.empty() || m.prefix.empty()) return;
		Rig rig(e, 64, e.ctx, model);
		if (!rig.pool) return;
		const Restored r = RestoreIntoPool(rig, m.seq, nullptr, GSeq{});
		CHECK_MSG(r.status == want && (want == GS::SSLM_OK ? r.seq.h != nullptr : r.raw_out == nullptr),
		          "BO-T7: %s, sequence save: expected %s, got %s%s", what.c_str(), Name(want), Name(r.status),
		          want == GS::SSLM_OK || r.raw_out == nullptr ? "" : " and a handle");
		const RestoredPrefix p = RestorePrefix(rig, m.prefix);
		CHECK_MSG(p.status == want && (want == GS::SSLM_OK ? p.p != nullptr : p.raw_out == nullptr),
		          "BO-T7: %s, prefix save: expected %s, got %s%s", what.c_str(), Name(want), Name(p.status),
		          want == GS::SSLM_OK || p.raw_out == nullptr ? "" : " and a handle");
	};
	const Made on_a = make(e.model(), "A"), on_a1 = make(a1.h, "A'");
	restore(e.model(), on_a, GS::SSLM_OK, "a save made on A, restored on A");
	restore(a1.h, on_a1, GS::SSLM_OK, "a save made on A', restored on A'");
	restore(a1.h, on_a, GS::SSLM_RESTORE_MODEL_MISMATCH, "a save made on A, restored on A' (record [A])");
	restore(e.model(), on_a1, GS::SSLM_RESTORE_MODEL_MISMATCH, "a save made on A', restored on A");
	// A dedicated sequence: sslm_gpu_seq_save and sslm_gpu_seq_restore compare the model hash at their own site.
	auto dedicated_save = [&](SslmGpuModelHandle* model, const char* on) {
		std::vector<uint8_t> blob;
		SslmGpuSequenceHandle* raw = OutSentinel<SslmGpuSequenceHandle>();
		const GS st = sslm_gpu_seq_create(e.ctx, model, 120, &raw);
		CHECK_MSG(st == GS::SSLM_OK && Real(raw), "BO-T7: construction: sslm_gpu_seq_create on %s: %s", on, Name(st));
		if (st != GS::SSLM_OK || !Real(raw)) return blob;
		GSeq s;
		s.h = raw;
		if (Prefill(e, s, PrefixTokens(65)) == GS::SSLM_OK) {
			DecodeN(e, s, 3);
			blob = Save(e, s.h);
		}
		CHECK_MSG(!blob.empty() && !IsMagic(blob, "SLM6"), "BO-T7: construction: no dedicated sequence save on %s", on);
		CHECK_MSG(sslm_gpu_seq_release(e.ctx, raw) == GS::SSLM_OK, "BO-T7: the dedicated sequence on %s did not release", on);
		return blob;
	};
	auto dedicated_restore = [&](SslmGpuModelHandle* model, const std::vector<uint8_t>& blob, GS want, const char* what) {
		if (blob.empty()) return;
		SslmGpuSequenceHandle* out = OutSentinel<SslmGpuSequenceHandle>();
		const GS st = sslm_gpu_seq_restore(e.ctx, model, blob.data(), blob.size(), &out);
		CHECK_MSG(st == want && (want == GS::SSLM_OK ? Real(out) : out == nullptr),
		          "BO-T7: %s, dedicated sequence save: expected %s, got %s%s", what, Name(want), Name(st),
		          want == GS::SSLM_OK || out == nullptr ? "" : " and a handle");
		if (st == GS::SSLM_OK && Real(out))
			CHECK_MSG(sslm_gpu_seq_release(e.ctx, out) == GS::SSLM_OK, "BO-T7: %s: the restored sequence did not release", what);
	};
	const std::vector<uint8_t> ded_a = dedicated_save(e.model(), "A"), ded_a1 = dedicated_save(a1.h, "A'");
	dedicated_restore(e.model(), ded_a, GS::SSLM_OK, "a save made on A, restored on A");
	dedicated_restore(a1.h, ded_a1, GS::SSLM_OK, "a save made on A', restored on A'");
	dedicated_restore(a1.h, ded_a, GS::SSLM_RESTORE_MODEL_MISMATCH, "a save made on A, restored on A' (record [A])");
	dedicated_restore(e.model(), ded_a1, GS::SSLM_RESTORE_MODEL_MISMATCH, "a save made on A', restored on A");
}

}  // namespace

int main(int argc, char** argv) {
	ParseFixtureArgs(argc, argv);
	InstallCrashNote();
	PrintAdapter("pcg_cell_base_origin");
	{
		Env e;
		if (e.Open(FixturePath(argc, argv))) {
			const std::vector<uint8_t> adapter = cpu::BuildAdapterBytes(e.fx.bytes, e.fx.view);
			CHECK_MSG(!adapter.empty(), "the synthetic adapter did not build");
			CHECK_MSG(bo::Derive(e.fx.bytes, {}) == e.fx.bytes, "construction: Derive(A, nothing) is not A");
			if (!adapter.empty()) {
				T2(e, adapter);
				T5(e, adapter);
				T6(e, adapter);
				T7(e);
			}
		}
	}
	CheckFloor("pcg_cell_base_origin", kCheckFloor);
	return FinishSuite("pcg_cell_base_origin");
}
