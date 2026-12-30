// SuperSLM 1.20.0, the base origin record (plan superslm-1p20-adapter-base-origin §2.1, §3): test-side
// builders shared by the CPU cells (tests/precache/e7_base_origin.cpp) and the GPU cell
// (tests/precache-gpu/pcg_cell_base_origin.cpp).
//
// Everything here is written from the format documents (docs/sslm_format.md: the 64-byte header, the 40-byte
// section descriptors, the integrity hash; the ORG1 table of the plan's §2.1), independently of the engine's
// loader and of tools/sslm_attach_*.py, so a cell's derived file does not reuse the code it grades.
#ifndef SUPERSLM_TESTS_SUPPORT_BASE_ORIGIN_FIXTURE_H
#define SUPERSLM_TESTS_SUPPORT_BASE_ORIGIN_FIXTURE_H

#include "superslm/sha256.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace base_origin_fixture {

using Hash = std::array<uint8_t, 32>;

constexpr uint32_t kBaseOriginType = 44;  // the plan's §2.1: SslmSectionType::BaseOrigin
constexpr uint32_t kRawDtype = 0;
constexpr size_t kHeaderBytes = 64, kDescBytes = 40, kHashOff = 32;

inline uint32_t Rd32(const uint8_t* p) {
	return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline uint64_t Rd64(const uint8_t* p) { return uint64_t(Rd32(p)) | (uint64_t(Rd32(p + 4)) << 32); }
inline void Wr32(uint8_t* p, uint32_t v) {
	for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}
inline void Wr64(uint8_t* p, uint64_t v) {
	for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i));
}
inline void Put32(std::vector<uint8_t>& b, uint32_t v) {
	for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}

// The stored integrity hash of an artifact (header bytes 32..63).
inline Hash IntegrityHash(const std::vector<uint8_t>& artifact) {
	Hash h{};
	if (artifact.size() >= kHeaderBytes) std::memcpy(h.data(), artifact.data() + kHashOff, 32);
	return h;
}

// A hash that is no artifact's: 32 bytes derived from `seed`, never all zero.
inline Hash FakeHash(uint32_t seed) {
	Hash h{};
	uint32_t x = seed * 2654435761u + 0x9e3779b9u;
	for (size_t i = 0; i < h.size(); ++i) {
		x = x * 1664525u + 1013904223u;
		h[i] = uint8_t(x >> 24);
	}
	h[0] |= 1;
	return h;
}

// ORG1, the plan's §2.1 table: magic, version, count, reserved, then count x 32 bytes, oldest first.
struct OriginKnobs {
	const char* magic = "ORG1";
	uint32_t version = 1;
	int64_t count = -1;      // -1: the number of hashes given
	uint32_t reserved = 0;
	int trim = 0;            // bytes removed from the end (> 0) or zero bytes appended (< 0)
};
inline std::vector<uint8_t> OriginPayload(const std::vector<Hash>& hashes, const OriginKnobs& k = OriginKnobs{}) {
	std::vector<uint8_t> b(k.magic, k.magic + 4);
	Put32(b, k.version);
	Put32(b, k.count < 0 ? uint32_t(hashes.size()) : uint32_t(k.count));
	Put32(b, k.reserved);
	for (const Hash& h : hashes) b.insert(b.end(), h.begin(), h.end());
	if (k.trim > 0) b.resize(b.size() - size_t(k.trim));
	if (k.trim < 0) b.resize(b.size() + size_t(-k.trim), 0);
	return b;
}

struct ExtraSection {
	uint32_t type = kBaseOriginType;
	uint32_t dtype = kRawDtype;
	std::vector<uint8_t> data;
	uint32_t alignment = 64;
};

// `artifact` re-serialized with every section it has (same order, dtype, element count, alignment and bytes; a
// section of a type in `drop` left out) followed by `extra`, the header flags kept, and the integrity hash
// recomputed (SHA-256 of the whole file with the hash field zero). Empty when `artifact` is not a readable
// container.
inline std::vector<uint8_t> Derive(const std::vector<uint8_t>& artifact, const std::vector<ExtraSection>& extra,
                                   const std::vector<uint32_t>& drop = {}) {
	if (artifact.size() < kHeaderBytes || std::memcmp(artifact.data(), "SSLM", 4) != 0) return {};
	const uint32_t count = Rd32(artifact.data() + 12);
	if (uint64_t(count) * kDescBytes > artifact.size() - kHeaderBytes) return {};
	struct Sec {
		uint32_t type, dtype, alignment;
		uint64_t elems;
		std::vector<uint8_t> data;
	};
	std::vector<Sec> secs;
	for (uint32_t i = 0; i < count; ++i) {
		const uint8_t* row = artifact.data() + kHeaderBytes + size_t(i) * kDescBytes;
		const uint64_t off = Rd64(row + 8), size = Rd64(row + 16);
		if (off > artifact.size() || size > artifact.size() - off) return {};
		bool dropped = false;
		for (uint32_t t : drop) dropped = dropped || t == Rd32(row);
		if (dropped) continue;
		secs.push_back({Rd32(row), Rd32(row + 4), Rd32(row + 32), Rd64(row + 24),
		                std::vector<uint8_t>(artifact.begin() + std::ptrdiff_t(off), artifact.begin() + std::ptrdiff_t(off + size))});
	}
	for (const ExtraSection& e : extra) secs.push_back({e.type, e.dtype, e.alignment, uint64_t(e.data.size()), e.data});
	std::vector<uint64_t> offs;
	uint64_t cursor = kHeaderBytes + secs.size() * kDescBytes;
	for (const Sec& s : secs) {
		const uint64_t a = s.alignment ? s.alignment : 1;
		cursor = (cursor + a - 1) / a * a;
		offs.push_back(cursor);
		cursor += s.data.size();
	}
	std::vector<uint8_t> out(size_t(cursor), 0);
	std::memcpy(out.data(), artifact.data(), 32);  // magic, version, header bytes, (count), flags, reserved, (size)
	Wr32(out.data() + 12, uint32_t(secs.size()));
	Wr64(out.data() + 24, cursor);
	for (size_t i = 0; i < secs.size(); ++i) {
		uint8_t* row = out.data() + kHeaderBytes + i * kDescBytes;
		Wr32(row, secs[i].type);
		Wr32(row + 4, secs[i].dtype);
		Wr64(row + 8, offs[i]);
		Wr64(row + 16, secs[i].data.size());
		Wr64(row + 24, secs[i].elems);
		Wr32(row + 32, secs[i].alignment);
		Wr32(row + 36, 0);
		if (!secs[i].data.empty()) std::memcpy(out.data() + offs[i], secs[i].data.data(), secs[i].data.size());
	}
	uint8_t digest[32];
	superslm::Sha256Hash(out.data(), out.size(), digest);
	std::memcpy(out.data() + kHashOff, digest, 32);
	return out;
}

// `artifact` with one BaseOrigin section of `payload` appended (an existing one is dropped first).
inline std::vector<uint8_t> WithOrigin(const std::vector<uint8_t>& artifact, const std::vector<uint8_t>& payload) {
	ExtraSection e;
	e.data = payload;
	return Derive(artifact, {e}, {kBaseOriginType});
}
inline std::vector<uint8_t> WithOrigin(const std::vector<uint8_t>& artifact, const std::vector<Hash>& hashes) {
	return WithOrigin(artifact, OriginPayload(hashes));
}

// An adapter artifact re-pointed at another base: its ADP1 base_artifact_hash (Provenance payload bytes 16..47)
// replaced by `base`, and the file re-sealed. Empty when the adapter has no ADP1 Provenance section.
inline std::vector<uint8_t> AdapterAgainst(const std::vector<uint8_t>& adapter, const Hash& base) {
	if (adapter.size() < kHeaderBytes) return {};
	std::vector<uint8_t> out = adapter;
	const uint32_t count = Rd32(out.data() + 12);
	bool done = false;
	for (uint32_t i = 0; i < count && !done; ++i) {
		const uint8_t* row = out.data() + kHeaderBytes + size_t(i) * kDescBytes;
		if (Rd32(row) != 1) continue;  // Provenance
		const uint64_t off = Rd64(row + 8), size = Rd64(row + 16);
		if (size < 48 || off + size > out.size() || std::memcmp(out.data() + off, "ADP1", 4) != 0) return {};
		std::memcpy(out.data() + off + 16, base.data(), 32);
		done = true;
	}
	if (!done) return {};
	std::memset(out.data() + kHashOff, 0, 32);
	uint8_t digest[32];
	superslm::Sha256Hash(out.data(), out.size(), digest);
	std::memcpy(out.data() + kHashOff, digest, 32);
	return out;
}

// The malformed records of the plan's T6, each alone, around a record that is otherwise good (it lists `good`).
// Each header word is wrong once in its low byte and once in a higher byte alone, and a hash is repeated both
// with and without the first entry taking part, so a reader that looks at one byte of a word, or compares
// every entry with the first only, accepts something here.
struct Malformed {
	const char* name;
	std::vector<uint8_t> payload;
};
inline std::vector<Malformed> MalformedRecords(const Hash& good) {
	std::vector<Malformed> m;
	auto knob = [&](const char* name, OriginKnobs k, std::vector<Hash> hashes) {
		m.push_back({name, OriginPayload(hashes, k)});
	};
	OriginKnobs k;
	k = OriginKnobs{}; k.magic = "ORG2"; knob("magic", k, {good});
	k = OriginKnobs{}; k.version = 2; knob("version 2", k, {good});
	k = OriginKnobs{}; k.version = 0; knob("version 0", k, {good});
	knob("count 0 (header only)", OriginKnobs{}, {});
	k = OriginKnobs{}; k.count = 0; knob("count 0 over one hash", k, {good});
	{
		std::vector<Hash> seventeen{good};
		for (uint32_t i = 1; i < 17; ++i) seventeen.push_back(FakeHash(100 + i));
		knob("count 17", OriginKnobs{}, seventeen);
	}
	k = OriginKnobs{}; k.reserved = 1; knob("reserved", k, {good});
	k = OriginKnobs{}; k.version = 0x101; knob("version 0x101", k, {good});
	k = OriginKnobs{}; k.version = 0x01000001; knob("version 0x01000001", k, {good});
	k = OriginKnobs{}; k.count = 0x101; knob("count 0x101 over one hash", k, {good});
	k = OriginKnobs{}; k.count = 0x10001; knob("count 0x10001 over one hash", k, {good});
	k = OriginKnobs{}; k.count = 0x01000001; knob("count 0x01000001 over one hash", k, {good});
	k = OriginKnobs{}; k.reserved = 0x100; knob("reserved 0x100", k, {good});
	k = OriginKnobs{}; k.reserved = 0x01000000; knob("reserved 0x01000000", k, {good});
	k = OriginKnobs{}; k.trim = 1; knob("size short by one", k, {good});
	k = OriginKnobs{}; k.trim = -1; knob("size long by one", k, {good});
	k = OriginKnobs{}; k.count = 2; knob("count 2 over one hash", k, {good});
	k = OriginKnobs{}; k.count = 1; knob("count 1 over two hashes", k, {good, FakeHash(7)});
	knob("a repeated hash (adjacent)", OriginKnobs{}, {good, good});
	knob("a repeated hash (first and last of three)", OriginKnobs{}, {FakeHash(8), good, FakeHash(8)});
	knob("a repeated hash (second and third of three)", OriginKnobs{}, {FakeHash(9), good, good});
	{
		std::vector<Hash> sixteen;
		for (uint32_t i = 0; i < 16; ++i) sixteen.push_back(FakeHash(300 + i));
		sixteen[15] = sixteen[14];
		knob("a repeated hash (the last two of sixteen)", OriginKnobs{}, sixteen);
	}
	m.push_back({"empty section", {}});
	{
		std::vector<uint8_t> cut = OriginPayload({good});
		cut.resize(15);
		m.push_back({"header cut to 15 bytes", cut});
	}
	return m;
}

}  // namespace base_origin_fixture

#endif  // SUPERSLM_TESTS_SUPPORT_BASE_ORIGIN_FIXTURE_H
