// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"
#include "ps2bp/governor.h"
#include "ps2bp/jit_memory.h"
#include "ps2bp/ps2_float.h"
#include "ps2bp/readback_ring.h"
#include "ps2bp/spsc_ring.h"
#include <bit>
#include <memory>
#include <thread>

using namespace ps2bp;

TEST(spsc_keeps_order_and_never_splits_packets)
{
	constexpr u64 kItems = 600000;
	auto ring = std::make_unique<SpscRing<u64, 1024>>();
	std::thread producer([&] {
		u64 n = 0;
		while (n < kItems)
		{
			u64 packet[3] = {n, n + 1, n + 2};
			if (ring->try_push(std::span<const u64>(packet)))
				n += 3;
			else
				std::this_thread::yield();
		}
	});
	u64 want = 0;
	bool ordered = true;
	while (want < kItems)
	{
		u64 buf[64];
		const std::size_t n = ring->pop(buf);
		for (std::size_t i = 0; i < n; i++)
			ordered &= buf[i] == want++;
		if (n == 0)
			std::this_thread::yield();
	}
	producer.join();
	CHECK(ordered && want == kItems);
}

TEST(spsc_full_and_oversized)
{
	SpscRing<u32, 4> r;
	const u32 five[5] = {};
	CHECK(!r.try_push(std::span<const u32>(five)));
	for (u32 i = 0; i < 4; i++)
		CHECK(r.try_push(i));
	CHECK(!r.try_push(9u));
	u32 out[8];
	CHECK(r.pop(out) == 4 && out[3] == 3 && r.pop(out) == 0);
}

TEST(ps2_float_clamp_covers_every_exponent)
{
	for (u32 hi = 0; hi < 0x1000; hi++) // every sign/exponent with mantissa samples
		for (u32 lo : {0u, 1u, 0x7FFFFu, 0xFFFFFu})
		{
			const u32 v = hi << 20 | lo;
			const bool special = (v & 0x7F800000u) == 0x7F800000u;
			const u32 want = !special ? v : (v >> 31) ? kNegMax : kPosMax;
			CHECK(clamp_bits(v) == want);
#if defined(__aarch64__)
			CHECK(vgetq_lane_u32(clamp_bits_neon(vdupq_n_u32(v)), 2) == want);
#endif
			const float f = std::bit_cast<float>(flush_denormal(v));
			CHECK((v & 0x7F800000u) != 0 || (std::bit_cast<u32>(f) & 0x7FFFFFFFu) == 0);
		}
}

#if defined(__aarch64__)
// Written in assembly on purpose: the compiler may move ordinary float maths
// across an FPCR write, because it does not know that the result depends on it.
static u32 fdiv_bits(u32 a, u32 b)
{
	float r;
	__asm__ __volatile__("fdiv %s0, %s1, %s2" : "=w"(r) : "w"(std::bit_cast<float>(a)), "w"(std::bit_cast<float>(b)));
	return std::bit_cast<u32>(r);
}
TEST(ps2_float_fpcr_rounds_to_zero_and_flushes)
{
	constexpr u32 one = 0x3F800000u, three = 0x40400000u, tiny = 1u;
	CHECK(fdiv_bits(one, three) == 0x3EAAAAABu);
	CHECK(fdiv_bits(tiny, one) == tiny);
	{
		GuestFpcr guest;
		CHECK(fdiv_bits(one, three) == 0x3EAAAAAAu);
		CHECK(fdiv_bits(tiny, one) == 0);
	}
	CHECK(fdiv_bits(one, three) == 0x3EAAAAABu); // restored
}
#endif

TEST(jit_memory_runs_and_patches_code)
{
	JitMemory mem(1);
	if (!mem.ok())
	{
		std::printf("       (no executable memory on this system, skipped)\n");
		return;
	}
	auto code = [](u8 n) -> std::vector<u8> {
#if defined(__aarch64__)
		const u32 mov = 0x52800000u | static_cast<u32>(n) << 5; // mov w0, #n
		return {static_cast<u8>(mov), static_cast<u8>(mov >> 8), static_cast<u8>(mov >> 16), static_cast<u8>(mov >> 24),
			0xC0, 0x03, 0x5F, 0xD6}; // ret
#else
		return {0xB8, n, 0, 0, 0, 0xC3}; // mov eax, n; ret
#endif
	};
	const auto run = reinterpret_cast<int (*)()>(reinterpret_cast<std::uintptr_t>(mem.rx()));
	for (u8 n = 1; n < 100; n++)
	{
		CHECK(mem.write(0, code(n)));
		CHECK(run() == n);
	}
	CHECK(!mem.write(mem.size(), code(1)));
}

TEST(readback_ring_states)
{
	using Ring = ReadbackRing<2>;
	Ring r;
	CHECK(r.find(1, 10, 0, 0).status == Ring::Status::Missing);
	const auto a = r.schedule(1, 10, 100, 0);
	CHECK(a && r.find(1, 10, 99, 0).status == Ring::Status::Wait && r.find(1, 10, 99, 0).timeline == 100);
	CHECK(r.find(1, 10, 100, 0).status == Ring::Status::Ready);
	CHECK(r.find(1, 11, 100, 0).status == Ring::Status::Missing); // drawn again since
	CHECK(r.find(1, 11, 100, 1).status == Ring::Status::Stale);
	CHECK(r.find(2, 10, 100, 9).status == Ring::Status::Missing);
	CHECK(r.schedule(1, 11, 101, 100) && r.schedule(1, 12, 102, 100));
	CHECK(!r.schedule(1, 13, 103, 100)); // both slots are still in flight
	CHECK(r.schedule(1, 13, 103, 101));
}

TEST(governor_drops_fast_climbs_slowly_and_respects_heat)
{
	Governor::Config c;
	Governor g(c);
	auto feed = [&](int n, FrameSample s) {
		Levels l;
		while (n-- > 0)
			l = g.update(s);
		return l;
	};
	CHECK((feed(19, {25, 8, Thermal::Nominal}) == Levels{0, 0})); // a short hitch is ignored
	CHECK((feed(1, {25, 8, Thermal::Nominal}) == Levels{0, 1})); // CPU bound: resolution stays
	CHECK((feed(500, {25, 25, Thermal::Fair}) == Levels{2, 2})); // capped
	CHECK((feed(5000, {5, 5, Thermal::Serious}) == Levels{2, 2})); // hot: no climbing
	CHECK((feed(899, {5, 5, Thermal::Nominal}) == Levels{2, 2}));
	CHECK((feed(1, {5, 5, Thermal::Nominal}) == Levels{1, 1}));
}
