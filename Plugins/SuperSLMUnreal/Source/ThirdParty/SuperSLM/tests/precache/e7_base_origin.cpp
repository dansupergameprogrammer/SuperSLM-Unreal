// SuperSLM 1.20.0, the base origin record (plan superslm-1p20-adapter-base-origin, D-SLM8601): an adapter maps
// on a base file that gained sections, when that file's BaseOrigin section (type 44, 'ORG1') lists the file the
// adapter was converted against. Cells AO<n>/E7, the plan's T1-T3 and T5-T7 on the CPU, all on the generated
// paged-KV fixture pkv_def (the E1 target's pinned B = 16) and the synthetic rank-1 adapter of
// pkv_budget_b_helpers.h. AO8 is the path the tools take (LoadAdapterArtifact over a geometry read from the base's
// view), which the C verbs do not exercise. T4 and T8 (the tools) are tools/test_sslm_attach_origin.py and
// tests/t3094-multicommand-s0/converter-v2/test_cv2_attach_origin.py. AO9 maps files the attach tool wrote: it
// reads them from the directory SUPERSLM_BASE_ORIGIN_TOOL_DIR names and checks nothing without it;
// tools/test_sslm_base_origin_engine.py writes the files, runs the cell and requires its checks.
//
// The derived files (A' = A with a record, and the malformed records) are built by
// tests/support/base_origin_fixture.h from the format documents, not by the engine or the attach tools.
//
// NOT COVERED HERE: that sslm_model_map frees its handle when it refuses a malformed record (AO6). No status or
// out-parameter shows a leak, and no leak detector runs these cells (the cloud's ASan job runs superslm_tests
// and the schema fast-decode allocation suite only).
//
// RED BEFORE THE ENGINE CHANGE: every derived file is refused at sslm_model_map (section type 44 is unknown), so
// AO2, AO3, AO5, AO6's controls and AO7 fail at their first map; AO1 (no record anywhere) is green on both sides.
#include "precache_common.h"
#include "paged-kv/pkv_budget_b_helpers.h"
#include "support/base_origin_fixture.h"
#include "superslm/adapter_marshal.h"
#include "superslm/model.h"

namespace {
using namespace pc;
namespace bo = base_origin_fixture;

std::vector<uint8_t> BytesOf(const Fixture& fx) { return std::vector<uint8_t>(fx.bytes.p, fx.bytes.p + fx.size); }

// A model mapped from bytes built in the cell. `fx` is a paged-KV Fixture over them (pkv_def's geometry, B pinned
// to 16 like the loader's), so the suite's pools, adapters and decode helpers run on it unchanged.
struct Derived {
    std::unique_ptr<Fixture> fx = std::make_unique<Fixture>();
    sslm_status status = SSLM_INVALID_ARGUMENT;
    sslm_model out = OutSentinel<sslm_model>();
    Derived(const Fixture& like, const std::vector<uint8_t>& bytes, const char* stem, bool expect_ok = true) {
        fx->stem = stem;
        fx->geo = like.geo;
        fx->vocab = like.vocab;
        if (bytes.empty()) {
            PKV_CHECK_MSG(false, "%s: the derived artifact did not build", stem);
            return;
        }
        fx->size = bytes.size();
        fx->bytes.Reset(bytes.size());
        std::memcpy(fx->bytes.p, bytes.data(), bytes.size());
        fx->sha = Sha(bytes.data(), bytes.size());
        status = sslm_model_map(fx->bytes.p, fx->size, &out);
        if (status == SSLM_OK && out && out != OutSentinel<sslm_model>()) {
            fx->model = out;
            fx->ok = true;
            PinFixtureB(fx.get(), 16);
        }
        if (expect_ok) PKV_CHECK_MSG(fx->ok, "%s: sslm_model_map returned %s (%d)", stem, AbiStatusName(status), int(status));
    }
    bool ok() const { return fx->ok; }
    bo::Hash hash() const { return bo::IntegrityHash(std::vector<uint8_t>(fx->bytes.p, fx->bytes.p + bo::kHeaderBytes)); }
};

// sslm_adapter_map of `bytes` on `model`: the status, and the handle released (or kept in *keep).
struct Mapped {
    AlignedBuf buf;
    sslm_adapter a = nullptr;
    sslm_status status = SSLM_INVALID_ARGUMENT;
    Mapped(const std::vector<uint8_t>& bytes, sslm_model model) {
        if (bytes.empty()) {
            PKV_CHECK_MSG(false, "an adapter artifact did not build");
            return;
        }
        buf.Reset(bytes.size());
        std::memcpy(buf.p, bytes.data(), bytes.size());
        sslm_adapter out = OutSentinel<sslm_adapter>();
        status = sslm_adapter_map(buf.p, bytes.size(), model, &out);
        if (status == SSLM_OK) {
            PKV_CHECK_MSG(out && out != OutSentinel<sslm_adapter>(), "sslm_adapter_map returned SSLM_OK and no handle");
            if (out != OutSentinel<sslm_adapter>()) a = out;
        } else {
            PKV_CHECK_MSG(out == nullptr, "a refused sslm_adapter_map left a handle (or did not clear the out-parameter)");
        }
    }
    ~Mapped() {
        if (a) sslm_adapter_release(a);
    }
};

void Maps(const std::vector<uint8_t>& adapter, const Fixture& base, const char* what) {
    Mapped m(adapter, base.model);
    PKV_CHECK_MSG(m.status == SSLM_OK, "%s: expected SSLM_OK, got %s (%d)", what, AbiStatusName(m.status), int(m.status));
}
void Refused(const std::vector<uint8_t>& adapter, const Fixture& base, const char* what) {
    Mapped m(adapter, base.model);
    PKV_CHECK_MSG(m.status == SSLM_ADAPTER_MODEL_MISMATCH, "%s: expected SSLM_ADAPTER_MODEL_MISMATCH, got %s (%d)", what,
                  AbiStatusName(m.status), int(m.status));
}

// 40 greedy tokens after a 65-token prompt, with `adapter` bound (or none).
std::vector<int32_t> Tokens(const Fixture& fx, sslm_adapter adapter) {
    Scene sc;
    PagePool& pool = sc.AddPool(fx.model, 600);
    sslm_seq seq = nullptr;
    Status(sslm_seq_create_budgeted(fx.model, &pool.pool, 120, &seq), SSLM_OK, "AO create");
    if (!seq) return {};
    sc.h.seqs.push_back(seq);
    if (adapter) Status(sslm_seq_set_adapter(seq, adapter), SSLM_OK, "AO adapter bind");
    Status(PrefillAll(fx.model, seq, Stream(41, 65, fx.vocab), 64), SSLM_OK, "AO prefill");
    std::vector<int32_t> out;
    Status(DecodeN(fx.model, seq, 40, &out), SSLM_OK, "AO decode");
    return out;
}

// T1: with no record anywhere, the rule is the old one.
void Unchanged1() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    Maps(adapter, A, "AO1: the adapter on the base it names");
    Refused(bo::AdapterAgainst(adapter, bo::FakeHash(1)), A, "AO1: an adapter naming another file, base without a record");
    Refused(bo::AdapterAgainst(adapter, bo::Hash{}), A, "AO1: an adapter naming the all-zero hash, base without a record");
    // The re-pointing helper itself: pointed back at A it is the original adapter, and maps.
    PKV_CHECK_MSG(bo::AdapterAgainst(adapter, bo::IntegrityHash(BytesOf(A))) == adapter,
                  "AO1: construction: AdapterAgainst(A's hash) is not the adapter built against A");
    // The deriving helper itself: A re-serialized with nothing added maps, and is A byte for byte, so a derived
    // file differs from A by its added section alone.
    PKV_CHECK_MSG(bo::Derive(BytesOf(A), {}) == BytesOf(A), "AO1: construction: Derive(A, nothing) is not A");
    // A base of other weights (pkv_qk) refuses it as before.
    const Fixture& other = GetFixture("pkv_qk");
    if (other.ok) Refused(adapter, other, "AO1: the adapter on another model");
}
PKV_CELL("AO1/E7", "E7", Unchanged1);

// T2: A' = A with a record listing A. The adapter maps, and decodes the same tokens on A' as on A.
void OneAncestor2() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    const bo::Hash hA = bo::IntegrityHash(a_bytes);
    Derived A1(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hA}), "AO2 A'");
    if (!A1.ok()) return;
    PKV_CHECK_MSG(A1.hash() != hA, "AO2: construction: A' has A's integrity hash");
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    Mapped on_a(adapter, A.model), on_a1(adapter, A1.fx->model);
    PKV_CHECK_MSG(on_a.status == SSLM_OK, "AO2: the adapter on A: %s", AbiStatusName(on_a.status));
    PKV_CHECK_MSG(on_a1.status == SSLM_OK, "AO2: the adapter converted against A on A' (record [A]): %s (%d)",
                  AbiStatusName(on_a1.status), int(on_a1.status));
    if (!on_a.a || !on_a1.a) return;
    const auto plain_a = Tokens(A, nullptr), plain_a1 = Tokens(*A1.fx, nullptr);
    const auto bound_a = Tokens(A, on_a.a), bound_a1 = Tokens(*A1.fx, on_a1.a);
    PKV_CHECK_MSG(plain_a.size() == 40 && plain_a == plain_a1, "AO2: the record changed the unadapted tokens");
    PKV_CHECK_MSG(bound_a.size() == 40 && bound_a == bound_a1, "AO2: the adapter-bound tokens on A' differ from A's");
    PKV_CHECK_MSG(bound_a != plain_a, "AO2: construction: the adapter does not change the tokens, so the cell shows nothing");
    // An adapter converted against A' itself also maps on A' (the base's own hash is still accepted).
    Maps(bo::AdapterAgainst(adapter, A1.hash()), *A1.fx, "AO2: an adapter naming A' on A'");
    // And the record is one-way: the adapter naming A' does not map on A.
    Refused(bo::AdapterAgainst(adapter, A1.hash()), A, "AO2: an adapter naming A' on A");
}
PKV_CELL("AO2/E7", "E7", OneAncestor2);

// T3: A'' re-derived once more (record [A, A']): adapters against A, A' and A'' all map. Then every position of a
// 16-long record, so no entry of the list is skipped.
void Chain3() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    const bo::Hash hA = bo::IntegrityHash(a_bytes);
    const std::vector<uint8_t> a1_bytes = bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hA});
    const bo::Hash hA1 = bo::IntegrityHash(a1_bytes);
    Derived A2(A, bo::WithOrigin(a1_bytes, std::vector<bo::Hash>{hA, hA1}), "AO3 A''");
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    if (A2.ok()) {
        Maps(adapter, *A2.fx, "AO3: the adapter naming A on A'' (record [A, A'])");
        Maps(bo::AdapterAgainst(adapter, hA1), *A2.fx, "AO3: the adapter naming A' on A'' (record [A, A'])");
        Maps(bo::AdapterAgainst(adapter, A2.hash()), *A2.fx, "AO3: the adapter naming A'' on A''");
        Refused(bo::AdapterAgainst(adapter, bo::FakeHash(3)), *A2.fx, "AO3: an adapter naming a file A'' does not list");
        Mapped bound(adapter, A2.fx->model), on_a(adapter, A.model);
        if (bound.a && on_a.a) {
            const auto on_a2 = Tokens(*A2.fx, bound.a);
            PKV_CHECK_MSG(on_a2.size() == 40 && on_a2 == Tokens(A, on_a.a), "AO3: the adapter-bound tokens on A'' differ from A's "
                          "(%zu tokens on A'')", on_a2.size());
        }
    }
    for (int n : {2, 3, 16}) {
        for (int at = 0; at < n; ++at) {
            std::vector<bo::Hash> list;
            for (int i = 0; i < n; ++i) list.push_back(i == at ? hA : bo::FakeHash(uint32_t(1000 + n * 32 + i)));
            const std::string tag = "AO3 record of " + std::to_string(n) + ", A at " + std::to_string(at);
            Derived D(A, bo::WithOrigin(a_bytes, list), tag.c_str());
            if (!D.ok()) continue;
            Maps(adapter, *D.fx, tag.c_str());
            // The other entries are accepted too (the first, the last and the middle of the list), and nothing else.
            if (at == 0) {
                for (int i = 1; i < n; ++i)
                    Maps(bo::AdapterAgainst(adapter, list[size_t(i)]), *D.fx, (tag + ": the entry at " + std::to_string(i)).c_str());
                Refused(bo::AdapterAgainst(adapter, bo::FakeHash(4)), *D.fx, (tag + ": a hash not in the list").c_str());
            }
        }
    }
}
PKV_CELL("AO3/E7", "E7", Chain3);

// T5: refusals at adapter map.
void Refusals5() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    const bo::Hash hA = bo::IntegrityHash(a_bytes);
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    // (a) a base with a record that does not list the adapter's hash
    Derived other(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{bo::FakeHash(11), bo::FakeHash(12)}), "AO5 record without A");
    if (other.ok()) {
        Refused(adapter, *other.fx, "AO5: a record [X, Y] and an adapter naming A");
        // (c) the all-zero hash against a record that does not list it
        Refused(bo::AdapterAgainst(adapter, bo::Hash{}), *other.fx, "AO5: a record [X, Y] and an adapter naming the all-zero hash");
        Maps(bo::AdapterAgainst(adapter, bo::FakeHash(12)), *other.fx, "AO5: control: the adapter naming Y on the record [X, Y]");
    }
    // A hash that differs from the listed one in one bit, at each end, is not the listed one.
    Derived one(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hA}), "AO5 record [A]");
    if (one.ok()) {
        for (size_t byte : {size_t{0}, size_t{15}, size_t{31}}) {
            bo::Hash flipped = hA;
            flipped[byte] ^= 0x80;
            Refused(bo::AdapterAgainst(adapter, flipped), *one.fx,
                    ("AO5: a hash one bit from the listed one (byte " + std::to_string(byte) + ")").c_str());
        }
        Refused(bo::AdapterAgainst(adapter, bo::Hash{}), *one.fx, "AO5: a record [A] and an adapter naming the all-zero hash");
        // The record that counts is the base's. An adapter artifact that itself carries a record listing the base
        // (or the base's ancestor), and names another file, is refused.
        const std::vector<uint8_t> stray = bo::AdapterAgainst(adapter, bo::FakeHash(13));
        Refused(bo::WithOrigin(stray, std::vector<bo::Hash>{hA, one.hash()}), *one.fx,
                "AO5: an adapter naming X whose own record lists the base and its ancestor");
        Refused(bo::WithOrigin(stray, std::vector<bo::Hash>{hA}), A, "AO5: the same adapter on A (no record on the base)");
    }
    // The record lives on the model handle for the life of the mapping. Two files of the same weights mapped at
    // once with different records: each handle answers from its own, and A's handle (no record) from neither.
    {
        const bo::Hash hX = bo::FakeHash(51);
        Derived d1(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hA}), "AO5 d1, record [A]");
        Derived d2(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hX}), "AO5 d2, record [X], mapped after d1");
        if (d1.ok() && d2.ok()) {
            Maps(adapter, *d1.fx, "AO5: the adapter naming A on d1 [A] while d2 [X] is mapped");
            Refused(bo::AdapterAgainst(adapter, hX), *d1.fx, "AO5: the adapter naming X on d1 [A] while d2 [X] is mapped");
            Refused(adapter, *d2.fx, "AO5: the adapter naming A on d2 [X] while d1 [A] is mapped");
            Maps(bo::AdapterAgainst(adapter, hX), *d2.fx, "AO5: the adapter naming X on d2 [X]");
        }
        Refused(bo::AdapterAgainst(adapter, hX), A, "AO5: the adapter naming X on A (no record) while d2 [X] is mapped");
    }
    // (b) a base with no record and another hash: unchanged behaviour (AO1 holds the rest).
    Refused(bo::AdapterAgainst(adapter, bo::FakeHash(14)), A, "AO5: no record, an adapter naming another file");
    // A geometry refusal is still a geometry refusal under a record: pkv_qk with a record listing A refuses A's
    // adapter (its q_proj rows are another width), and not as a base mismatch that the record waved through.
    const Fixture& qk = GetFixture("pkv_qk");
    if (qk.ok) {
        Derived forged(qk, bo::WithOrigin(BytesOf(qk), std::vector<bo::Hash>{hA}), "AO5 pkv_qk claiming A");
        if (forged.ok()) {
            Mapped m(adapter, forged.fx->model);
            PKV_CHECK_MSG(m.status == SSLM_ARTIFACT_REJECTED, "AO5: A's adapter on another model whose record claims A: expected "
                          "SSLM_ARTIFACT_REJECTED (the geometry checks still run), got %s (%d)", AbiStatusName(m.status), int(m.status));
        }
    }
}
PKV_CELL("AO5/E7", "E7", Refusals5);

// T6: malformed records are refused at model map, each alone.
void Malformed6() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    const bo::Hash hA = bo::IntegrityHash(a_bytes);
    // Controls: the good record the malformed ones are cut from maps, and so do the bounds (1 and 16 entries).
    {
        Derived good(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{hA}), "AO6 control: record [A]");
        std::vector<bo::Hash> sixteen{hA};
        for (uint32_t i = 1; i < 16; ++i) sixteen.push_back(bo::FakeHash(100 + i));
        Derived full(A, bo::WithOrigin(a_bytes, sixteen), "AO6 control: a 16-long record");
    }
    for (const bo::Malformed& m : bo::MalformedRecords(hA)) {
        Derived d(A, bo::WithOrigin(a_bytes, m.payload), m.name, false);
        PKV_CHECK_MSG(d.status == SSLM_ARTIFACT_REJECTED && d.out == nullptr,
                      "AO6: a record with %s: expected SSLM_ARTIFACT_REJECTED and a null handle, got %s (%d)%s", m.name,
                      AbiStatusName(d.status), int(d.status), d.out == nullptr ? "" : " and a handle");
    }
    // The container's own rules hold for the new type: the dtype is Raw, and there is at most one section.
    {
        bo::ExtraSection wrong;
        wrong.data = bo::OriginPayload({hA});
        wrong.dtype = 2;  // Int32: 48 bytes is a whole number of elements, so only the dtype rule refuses it
        std::vector<uint8_t> bytes = bo::Derive(a_bytes, {wrong});
        // Derive wrote elem_count = byte size; an Int32 section's is bytes / 4.
        const uint32_t count = bo::Rd32(bytes.data() + 12);
        bo::Wr64(bytes.data() + bo::kHeaderBytes + size_t(count - 1) * bo::kDescBytes + 24, wrong.data.size() / 4);
        std::memset(bytes.data() + bo::kHashOff, 0, 32);
        uint8_t digest[32];
        superslm::Sha256Hash(bytes.data(), bytes.size(), digest);
        std::memcpy(bytes.data() + bo::kHashOff, digest, 32);
        Derived d(A, bytes, "AO6 dtype", false);
        PKV_CHECK_MSG(d.status == SSLM_ARTIFACT_REJECTED && d.out == nullptr, "AO6: a BaseOrigin section of dtype Int32: got %s (%d)",
                      AbiStatusName(d.status), int(d.status));
        bo::ExtraSection one, two;
        one.data = bo::OriginPayload({hA});
        two.data = bo::OriginPayload({bo::FakeHash(21)});
        Derived dup(A, bo::Derive(a_bytes, {one, two}), "AO6 two sections", false);
        PKV_CHECK_MSG(dup.status == SSLM_ARTIFACT_REJECTED && dup.out == nullptr, "AO6: two BaseOrigin sections: got %s (%d)",
                      AbiStatusName(dup.status), int(dup.status));
    }
    // An adapter artifact has no use for the section. One that carries a well-formed record maps where it mapped;
    // one that carries a malformed record is refused as a malformed artifact, never read as if it were absent.
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    Maps(bo::WithOrigin(adapter, std::vector<bo::Hash>{bo::FakeHash(22)}), A, "AO6: an adapter carrying a well-formed record");
    for (const bo::Malformed& m : bo::MalformedRecords(hA)) {
        Mapped bad(bo::WithOrigin(adapter, m.payload), A.model);
        PKV_CHECK_MSG(bad.status == SSLM_ARTIFACT_REJECTED, "AO6: an adapter carrying a record with %s: expected "
                      "SSLM_ARTIFACT_REJECTED, got %s (%d)", m.name, AbiStatusName(bad.status), int(bad.status));
    }
    // The order is part of the contract: the adapter's own record is checked first, so an adapter that carries a
    // malformed record and names another file is a malformed artifact, not a base mismatch.
    {
        const std::vector<uint8_t> stray = bo::AdapterAgainst(adapter, bo::FakeHash(53));
        Refused(stray, A, "AO6: control: the adapter naming another file, without a record");
        Mapped bad(bo::WithOrigin(stray, bo::OriginPayload({hA, hA})), A.model);
        PKV_CHECK_MSG(bad.status == SSLM_ARTIFACT_REJECTED, "AO6: an adapter naming another file and carrying a malformed "
                      "record: expected SSLM_ARTIFACT_REJECTED, got %s (%d)", AbiStatusName(bad.status), int(bad.status));
    }
}
PKV_CELL("AO6/E7", "E7", Malformed6);

// T7: the identity of a save is still the file's own hash. A sequence save, a prefix save and a delta prefix save
// made on A are refused on A', and the other way round; each restores on the model that made it.
void SavesKeepIdentity7() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    Derived A1(A, bo::WithOrigin(a_bytes, std::vector<bo::Hash>{bo::IntegrityHash(a_bytes)}), "AO7 A'");
    if (!A1.ok()) return;
    struct Made {
        std::vector<uint8_t> seq, prefix;
    };
    auto make = [](const Fixture& fx) {
        Made m;
        Scene sc;
        PagePool& pool = sc.AddPool(fx.model, 600);
        sslm_seq s = BudgetSeq(fx, &pool.pool, 120, sc.h);
        if (s && PrefillAll(fx.model, s, Stream(41, 65, fx.vocab), 64) == SSLM_OK && DecodeN(fx.model, s, 3, nullptr) == SSLM_OK)
            m.seq = pkv::budget_a::Save(s);
        sslm_prefix p = Root(fx, &pool.pool, sc.h, 65);
        if (p) m.prefix = Save(p);
        PKV_CHECK_MSG(!m.seq.empty() && !m.prefix.empty(), "AO7: construction: no sequence or prefix save on %s", fx.stem.c_str());
        return m;
    };
    auto restore = [](const Fixture& fx, const Made& m, sslm_status want, const char* what) {
        Scene sc;
        PagePool& pool = sc.AddPool(fx.model, 600);
        sslm_seq s = OutSentinel<sslm_seq>();
        const sslm_status ss = m.seq.empty() ? SSLM_INVALID_ARGUMENT
                                             : sslm_seq_restore(fx.model, &pool.pool, m.seq.data(), m.seq.size(), &s);
        PKV_CHECK_MSG(ss == want, "AO7: %s, sequence save: expected %s, got %s (%d)", what, AbiStatusName(want), AbiStatusName(ss), int(ss));
        if (ss == SSLM_OK && s && s != OutSentinel<sslm_seq>()) sc.h.seqs.push_back(s);
        sslm_prefix p = nullptr;
        const sslm_status ps = m.prefix.empty() ? SSLM_INVALID_ARGUMENT : Restore(fx, &pool.pool, m.prefix, nullptr, &p);
        PKV_CHECK_MSG(ps == want, "AO7: %s, prefix save: expected %s, got %s (%d)", what, AbiStatusName(want), AbiStatusName(ps), int(ps));
        if (ps == SSLM_OK && p && p != OutSentinel<sslm_prefix>()) sc.h.prefixes.push_back(p);
    };
    const Made on_a = make(A), on_a1 = make(*A1.fx);
    restore(A, on_a, SSLM_OK, "a save made on A, restored on A");
    restore(*A1.fx, on_a1, SSLM_OK, "a save made on A', restored on A'");
    restore(*A1.fx, on_a, SSLM_RESTORE_MODEL_MISMATCH, "a save made on A, restored on A' (record [A])");
    restore(A, on_a1, SSLM_RESTORE_MODEL_MISMATCH, "a save made on A', restored on A");
    // A delta prefix blob keeps the file's identity too. The parent is made on each model from the same tokens (the
    // rows are equal, so only the model identity can refuse).
    {
        struct Fam {
            Scene sc;
            PagePool* pool = nullptr;
            sslm_prefix parent = nullptr;
            std::vector<uint8_t> delta;
        };
        auto family = [](const Fixture& fx, Fam& f) {
            f.pool = &f.sc.AddPool(fx.model, 600);
            f.parent = Root(fx, &f.pool->pool, f.sc.h, 65);
            if (!f.parent) return;
            sslm_prefix child = nullptr;
            Status(sslm_prefix_begin_from(f.parent, 40, &child), SSLM_OK, "AO7 begin_from");
            if (!child) return;
            f.sc.h.prefixes.push_back(child);
            Status(PrefixPrefillAll(fx.model, child, Stream(62, 40, fx.vocab), 64), SSLM_OK, "AO7 child prefill");
            Status(sslm_prefix_freeze(child), SSLM_OK, "AO7 child freeze");
            size_t n = 0;
            if (sslm_prefix_save_delta(child, nullptr, &n) != SSLM_BUFFER_TOO_SMALL) return;
            f.delta.resize(n);
            if (sslm_prefix_save_delta(child, f.delta.data(), &n) != SSLM_OK) f.delta.clear();
        };
        Fam fam_a, fam_a1;
        family(A, fam_a);
        family(*A1.fx, fam_a1);
        PKV_CHECK_MSG(!fam_a.delta.empty() && !fam_a1.delta.empty(), "AO7: construction: no delta prefix save");
        if (!fam_a.delta.empty() && !fam_a1.delta.empty()) {
            auto restore_delta = [](const Fixture& fx, Fam& where, const std::vector<uint8_t>& delta, sslm_status want, const char* what) {
                sslm_prefix p = nullptr;
                const sslm_status st = Restore(fx, &where.pool->pool, delta, where.parent, &p);
                PKV_CHECK_MSG(st == want, "AO7: %s: expected %s, got %s (%d)", what, AbiStatusName(want), AbiStatusName(st), int(st));
                if (st == SSLM_OK && p && p != OutSentinel<sslm_prefix>()) where.sc.h.prefixes.push_back(p);
            };
            restore_delta(A, fam_a, fam_a.delta, SSLM_OK, "a delta save made on A, restored on A");
            restore_delta(*A1.fx, fam_a1, fam_a1.delta, SSLM_OK, "a delta save made on A', restored on A'");
            restore_delta(*A1.fx, fam_a1, fam_a.delta, SSLM_RESTORE_MODEL_MISMATCH, "a delta save made on A, restored on A' (record [A])");
            restore_delta(A, fam_a, fam_a1.delta, SSLM_RESTORE_MODEL_MISMATCH, "a delta save made on A', restored on A");
        }
    }
    // A pin, not a test of T7: ValidateAmplifyingFoldBaseHash takes two hashes and no record, so it is plain
    // equality whatever a base lists. The adapter maps' own use of it is graded by AO1 to AO5.
    std::array<uint8_t, superslm::kIntegrityHashBytes> x = bo::FakeHash(31), y = bo::FakeHash(32);
    std::string err;
    PKV_CHECK(superslm::ValidateAmplifyingFoldBaseHash(x, x, &err) == superslm::SslmModelStatus::Ok);
    PKV_CHECK(superslm::ValidateAmplifyingFoldBaseHash(x, y, &err) == superslm::SslmModelStatus::AmplifyingFoldBaseHashMismatch);
}
PKV_CELL("AO7/E7", "E7", SavesKeepIdentity7);

// The tools' path (sslm_generate, the LoRA switch demo): a BaseModelGeometry filled from the base's own view, its
// record read through SslmModelView::ReadBaseOrigin, then LoadAdapterArtifact / PopulateAdapterFromView. A geometry
// that leaves the record at its default behaves as before 1.20.0.
void ToolsPath8() {
    const Fixture& A = GetFixture("pkv_def");
    if (!A.ok) return;
    const std::vector<uint8_t> a_bytes = BytesOf(A);
    const bo::Hash hA = bo::IntegrityHash(a_bytes);
    const std::vector<uint8_t> a1_bytes = bo::WithOrigin(a_bytes, std::vector<bo::Hash>{bo::FakeHash(41), hA});
    const std::vector<uint8_t> adapter = pkv::budget_b::BuildAdapterBytes(A);
    superslm::SslmModelView base, adp;
    std::string err;
    const bool loaded = superslm::SslmModel::Load(a1_bytes.data(), a1_bytes.size(), base, &err) == superslm::SslmModelStatus::Ok &&
                        superslm::SslmModel::Load(adapter.data(), adapter.size(), adp, &err) == superslm::SslmModelStatus::Ok;
    PKV_CHECK_MSG(loaded, "AO8: construction: a view did not load (%s)", err.c_str());
    if (!loaded) return;
    superslm_adapter::BaseModelGeometry geo;
    geo.num_hidden_layers = base.config.num_hidden_layers;
    geo.hidden_size = base.config.hidden_size;
    geo.intermediate_size = base.config.intermediate_size;
    geo.kv_hidden_size = uint64_t{base.config.num_key_value_heads} * base.config.head_dim;
    geo.q_width = uint64_t{base.config.num_attention_heads} * base.config.head_dim;
    geo.base_artifact_hash = base.RawIntegrityHash();
    auto populate = [&](const superslm::SslmModelView& view, const superslm_adapter::BaseModelGeometry& g, std::string* why) {
        superslm_adapter::AdapterMeta meta;
        std::vector<superslm::LayerAdapter> layers;
        return superslm_adapter::PopulateAdapterFromView(view, g, meta, layers, why);
    };
    using St = superslm_adapter::AdapterLoadStatus;
    // The record left at its default: the old rule, and the adapter (it names A, the base is A') is refused.
    std::string why;
    PKV_CHECK_MSG(populate(adp, geo, &why) == St::BaseHashMismatch, "AO8: a geometry without the record accepted A's adapter on A'");
    PKV_CHECK_MSG(why.find("mismatch") != std::string::npos, "AO8: the refusal's text: %s", why.c_str());
    // The text mentions the origin record exactly when the base has one.
    PKV_CHECK_MSG(why.find("origin record") == std::string::npos, "AO8: no record, yet the refusal names one: %s", why.c_str());
    {
        superslm_adapter::BaseModelGeometry other = geo;
        other.base_origin.count = 1;
        other.base_origin.ancestors[0] = bo::FakeHash(42);
        std::string with_record;
        PKV_CHECK_MSG(populate(adp, other, &with_record) == St::BaseHashMismatch &&
                      with_record.find("mismatch") != std::string::npos && with_record.find("origin record") != std::string::npos,
                      "AO8: a record that does not list the adapter's base: the refusal's text: %s", with_record.c_str());
    }
    // The record read from the base's view.
    const char* reason = nullptr;
    PKV_CHECK_MSG(base.ReadBaseOrigin(geo.base_origin, &reason) && geo.base_origin.count == 2 && reason == nullptr,
                  "AO8: ReadBaseOrigin on A' (record [X, A]): count %u", geo.base_origin.count);
    PKV_CHECK_MSG(geo.base_origin.ancestors[0] == bo::FakeHash(41) && geo.base_origin.ancestors[1] == hA, "AO8: the record's order");
    why.clear();
    PKV_CHECK_MSG(populate(adp, geo, &why) == St::Ok, "AO8: the adapter naming A with A' (record [X, A])'s geometry: %s", why.c_str());
    // A view with no section reads as "no record" and resets what the caller passed.
    superslm::SslmModelView plain;
    PKV_CHECK(superslm::SslmModel::Load(a_bytes.data(), a_bytes.size(), plain, &err) == superslm::SslmModelStatus::Ok);
    superslm::SslmBaseOrigin stale = geo.base_origin;
    PKV_CHECK_MSG(plain.ReadBaseOrigin(stale) && stale.count == 0, "AO8: ReadBaseOrigin on A (no section) left count %u", stale.count);
    // A malformed section: false, a reason, and "no record".
    const std::vector<uint8_t> bad_bytes = bo::WithOrigin(a_bytes, bo::OriginPayload({hA, hA}));
    superslm::SslmModelView bad;
    if (superslm::SslmModel::Load(bad_bytes.data(), bad_bytes.size(), bad, &err) == superslm::SslmModelStatus::Ok) {
        stale = geo.base_origin;
        reason = nullptr;
        PKV_CHECK_MSG(!bad.ReadBaseOrigin(stale, &reason) && stale.count == 0 && reason && *reason,
                      "AO8: ReadBaseOrigin on a repeated hash: accepted, or kept a record, or gave no reason");
    } else {
        PKV_CHECK_MSG(false, "AO8: construction: the file with a malformed record does not load as a view (%s)", err.c_str());
    }
    // An adapter view that carries a malformed record is refused as a malformed artifact, with a reason.
    const std::vector<uint8_t> bad_adapter = bo::WithOrigin(adapter, bo::OriginPayload({hA, hA}));
    superslm::SslmModelView bad_adp;
    if (superslm::SslmModel::Load(bad_adapter.data(), bad_adapter.size(), bad_adp, &err) == superslm::SslmModelStatus::Ok) {
        why.clear();
        PKV_CHECK_MSG(populate(bad_adp, geo, &why) == St::ModelRejected && why.find("BaseOrigin") != std::string::npos,
                      "AO8: an adapter view with a malformed record: %s", why.c_str());
    } else {
        PKV_CHECK_MSG(false, "AO8: construction: the adapter with a malformed record does not load as a view");
    }
}
PKV_CELL("AO8/E7", "E7", ToolsPath8);

// The attach tool's own files through the C verbs. The directory holds base.sslm (a model), attached.sslm (the
// model with its tokenizer attached by tools/sslm_attach_tokenizer.py, which writes the record),
// attached-no-origin.sslm (the same with --no-origin) and adapter.sslm (converted against base.sslm).
void ToolFiles9() {
    const char* dir = std::getenv("SUPERSLM_BASE_ORIGIN_TOOL_DIR");
    if (!dir || !*dir) {
        std::printf("AO9: SUPERSLM_BASE_ORIGIN_TOOL_DIR is not set; nothing to read, no checks "
                    "(tools/test_sslm_base_origin_engine.py runs this cell on the tool's files)\n");
        return;
    }
    struct File {
        AlignedBuf buf;
        size_t size = 0;
        sslm_model model = nullptr;
        ~File() {
            if (model) sslm_model_unmap(model);
        }
    };
    auto map_model = [&](const char* name, File& f) {
        std::vector<uint8_t> raw;
        PKV_CHECK_MSG(ReadAll(std::string(dir) + "/" + name, &raw) && !raw.empty(), "AO9: %s is missing from %s", name, dir);
        if (raw.empty()) return;
        f.size = raw.size();
        f.buf.Reset(raw.size());
        std::memcpy(f.buf.p, raw.data(), raw.size());
        sslm_model out = OutSentinel<sslm_model>();
        const sslm_status st = sslm_model_map(f.buf.p, f.size, &out);
        PKV_CHECK_MSG(st == SSLM_OK && out && out != OutSentinel<sslm_model>(), "AO9: sslm_model_map(%s): %s (%d)", name,
                      AbiStatusName(st), int(st));
        if (st == SSLM_OK && out != OutSentinel<sslm_model>()) f.model = out;
    };
    std::vector<uint8_t> adapter;
    PKV_CHECK_MSG(ReadAll(std::string(dir) + "/adapter.sslm", &adapter) && !adapter.empty(), "AO9: adapter.sslm is missing from %s", dir);
    {
        File base, attached, plain;
        map_model("base.sslm", base);
        map_model("attached.sslm", attached);
        map_model("attached-no-origin.sslm", plain);
        if (adapter.empty() || !base.model || !attached.model || !plain.model) return;
        PKV_CHECK_MSG(bo::IntegrityHash(std::vector<uint8_t>(attached.buf.p, attached.buf.p + bo::kHeaderBytes)) !=
                          bo::IntegrityHash(std::vector<uint8_t>(base.buf.p, base.buf.p + bo::kHeaderBytes)),
                      "AO9: construction: the attached file has the base's integrity hash");
        {
            Mapped m(adapter, base.model);
            PKV_CHECK_MSG(m.status == SSLM_OK, "AO9: the adapter on the base it was converted against: %s (%d)",
                          AbiStatusName(m.status), int(m.status));
        }
        {
            Mapped m(adapter, attached.model);
            PKV_CHECK_MSG(m.status == SSLM_OK, "AO9: the adapter on the file the attach tool wrote from that base: %s (%d)",
                          AbiStatusName(m.status), int(m.status));
        }
        {
            Mapped m(adapter, plain.model);
            PKV_CHECK_MSG(m.status == SSLM_ADAPTER_MODEL_MISMATCH, "AO9: the adapter on the tool's --no-origin file: expected "
                          "SSLM_ADAPTER_MODEL_MISMATCH, got %s (%d)", AbiStatusName(m.status), int(m.status));
        }
    }
}
PKV_CELL("AO9/E7", "E7", ToolFiles9);

}  // namespace
