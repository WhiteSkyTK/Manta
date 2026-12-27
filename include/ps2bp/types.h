// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>

namespace ps2bp
{
	using u8 = std::uint8_t;
	using u16 = std::uint16_t;
	using u32 = std::uint32_t;
	using u64 = std::uint64_t;
	using s32 = std::int32_t;

	// Apple ARM64 cores use 128-byte cache lines; most Android cores use 64.
	// 128 is correct on both.
	inline constexpr std::size_t kCacheLine = 128;
} // namespace ps2bp
