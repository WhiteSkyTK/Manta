// SPDX-License-Identifier: GPL-3.0-or-later
// PS2 FPU/VU values on IEEE hardware. The PS2 has no NaN or infinity: exponent
// 255 is an ordinary huge number. It also has no denormals and rounds to zero.
// Set FPCR.FZ and FPCR.RMode=0b11 (toward zero) while guest code runs, then
// clamp the results that games depend on.
#pragma once
#include "ps2bp/types.h"
#include <algorithm>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace ps2bp
{
	inline constexpr u32 kPosMax = 0x7F7FFFFFu; // +FLT_MAX
	inline constexpr u32 kNegMax = 0xFF7FFFFFu; // -FLT_MAX

	// +inf/+NaN -> +FLT_MAX and -inf/-NaN -> -FLT_MAX. Everything else is
	// unchanged. Integer min keeps the sign of a NaN, which FMIN/FMAX would not.
	constexpr u32 clamp_bits(u32 v)
	{
		const s32 s = std::min(static_cast<s32>(v), static_cast<s32>(kPosMax));
		return std::min(static_cast<u32>(s), kNegMax);
	}

	constexpr u32 flush_denormal(u32 v) { return (v & 0x7F800000u) ? v : (v & 0x80000000u); }

#if defined(__aarch64__)
	// The two instructions the VU recompiler emits per clamped register.
	inline uint32x4_t clamp_bits_neon(uint32x4_t v)
	{
		const int32x4_t s = vminq_s32(vreinterpretq_s32_u32(v), vdupq_n_s32(static_cast<s32>(kPosMax)));
		return vminq_u32(vreinterpretq_u32_s32(s), vdupq_n_u32(kNegMax));
	}

	// Wrap calls into JIT code with this. Do not wrap C++ float expressions: the
	// compiler may move them across the FPCR write.
	struct GuestFpcr
	{
		static constexpr u64 kFZ = 1ull << 24;
		static constexpr u64 kRZ = 3ull << 22;
		u64 saved;
		GuestFpcr()
		{
			__asm__ __volatile__("mrs %0, fpcr" : "=r"(saved));
			const u64 v = saved | kFZ | kRZ;
			__asm__ __volatile__("msr fpcr, %0" : : "r"(v));
		}
		~GuestFpcr() { __asm__ __volatile__("msr fpcr, %0" : : "r"(saved)); }
		GuestFpcr(const GuestFpcr&) = delete;
		GuestFpcr& operator=(const GuestFpcr&) = delete;
	};
#endif
} // namespace ps2bp
