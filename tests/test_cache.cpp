// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"
#include "ps2bp/cache_file.h"
#include "ps2bp/cache_key.h"
#include <fstream>
#include <iterator>
#include <unistd.h>

using namespace ps2bp;
namespace fs = std::filesystem;

namespace
{
	std::vector<u8> seq(std::size_t n, u32 mul, u32 add)
	{
		std::vector<u8> v(n);
		for (std::size_t i = 0; i < n; i++)
			v[i] = static_cast<u8>(i * mul + add);
		return v;
	}
	struct TempDir
	{
		fs::path dir = fs::temp_directory_path() / ("ps2bp-" + std::to_string(::getpid()));
		TempDir() { fs::create_directories(dir); }
		~TempDir() { fs::remove_all(dir); }
		CacheFile::Config cfg(u64 fp = 1, u64 cap = 1 << 20) const { return {dir / "c.bin", CacheKind::Shader, fp, cap}; }
	};
	std::vector<u8> slurp(const fs::path& p)
	{
		std::ifstream in(p, std::ios::binary);
		return {std::istreambuf_iterator<char>(in), {}};
	}
	void dump(const fs::path& p, std::span<const u8> d)
	{
		std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
	}
	std::vector<u8> key(u32 i) { return seq(5 + i % 7, 3, i); }
	std::vector<u8> value(u32 i) { return seq(20 + i * 3, 11, i); }
	void fill(CacheFile& c, u32 n)
	{
		for (u32 i = 0; i < n; i++)
			c.put(key(i), value(i));
	}
	bool same(std::span<const u8> a, std::span<const u8> b) { return std::equal(a.begin(), a.end(), b.begin(), b.end()); }
} // namespace

TEST(xxh64_matches_reference_vectors) // from the python xxhash package
{
	CHECK(xxh64({}) == 0xEF46DB3751D8E999ull);
	CHECK(xxh64(seq(1, 0, 'a')) == 0xD24EC4F1A98C6E5Bull);
	CHECK(xxh64(seq(3, 1, 'a')) == 0x44BC2CF5AD770999ull);
	CHECK(xxh64(seq(101, 1, 0)) == 0xE99038495F85381Eull);
	CHECK(xxh64(seq(101, 1, 0), 0x9E3779B1u) == 0xA1C6D4174C37136Dull);
	CHECK(xxh64(seq(1000, 7, 3)) == 0x5F235FA033F1A3FBull);
	CHECK(crc32(std::vector<u8>{'1', '2', '3', '4', '5', '6', '7', '8', '9'}) == 0xCBF43926u);
}

TEST(key_fields_cannot_run_together)
{
	CHECK(KeyBuilder{}.add(1, "ab").add(1, "c").hash() != KeyBuilder{}.add(1, "a").add(1, "bc").hash());
	Fingerprint a{.emulator_build = "x", .game_serial = "SCUS-97429", .game_crc = 0x3091E6FB}, b = a;
	CHECK(a.value() == b.value());
	b.gpu_driver = "new driver";
	CHECK(a.value() != b.value());
}

TEST(cache_round_trip_and_fingerprint)
{
	TempDir t;
	CacheFile a(t.cfg());
	CHECK(!a.load().header_ok); // no file yet
	fill(a, 40);
	CHECK(a.save());
	CacheFile b(t.cfg());
	CHECK(b.load().loaded == 40);
	for (u32 i = 0; i < 40; i++)
		CHECK(same(b.find(key(i)).value(), value(i)));
	CHECK(!b.find(seq(4, 1, 1)));
	CacheFile other(t.cfg(2)); // e.g. after a driver update
	const auto r = other.load();
	CHECK(!r.header_ok && r.loaded == 0);
	CHECK(std::distance(fs::directory_iterator(t.dir), {}) == 1); // no temp file left
}

TEST(cache_survives_every_single_byte_corruption)
{
	TempDir t;
	CacheFile a(t.cfg());
	fill(a, 6);
	CHECK(a.save());
	const auto good = slurp(t.cfg().path);
	for (std::size_t at = 0; at < good.size(); at++)
	{
		auto bad = good;
		bad[at] ^= 0x41;
		dump(t.cfg().path, bad);
		CacheFile b(t.cfg());
		const auto r = b.load();
		if (r.header_ok)
			CHECK(r.loaded >= 5); // one bad byte costs at most one record
		for (u32 i = 0; i < 6; i++)
			if (const auto v = b.find(key(i)))
				CHECK(same(*v, value(i))); // never a wrong payload
	}
}

TEST(cache_survives_truncation_at_every_length)
{
	TempDir t;
	CacheFile a(t.cfg());
	fill(a, 6);
	CHECK(a.save());
	const auto good = slurp(t.cfg().path);
	for (std::size_t n = 0; n < good.size(); n++)
	{
		dump(t.cfg().path, std::span(good).first(n));
		CacheFile b(t.cfg());
		b.load();
		for (u32 i = 0; i < 6; i++)
			if (const auto v = b.find(key(i)))
				CHECK(same(*v, value(i)));
	}
}

TEST(cache_evicts_least_recently_used)
{
	TempDir t;
	CacheFile a(t.cfg(1, 64 + 3 * 1064)); // room for three
	for (u8 i = 0; i < 4; i++)
		a.put(seq(8, 0, i), seq(1024, 1, i)); // 32 + 8 + 1024 = 1064 bytes each
	CHECK(a.find(seq(8, 0, 0)).has_value()); // 0 is now the newest, 1 the oldest
	CHECK(a.save() && a.size() == 3);
	CacheFile b(t.cfg());
	CHECK(b.load().loaded == 3);
	CHECK(b.find(seq(8, 0, 0)) && !b.find(seq(8, 0, 1)));
}

TEST(cache_failed_save_keeps_the_entries)
{
	TempDir t;
	auto cfg = t.cfg();
	cfg.path = t.dir / "missing" / "c.bin";
	CacheFile a(cfg);
	fill(a, 3);
	CHECK(!a.save() && a.size() == 3);
}
