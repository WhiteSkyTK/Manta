// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps2bp/cache_key.h"
#include <array>
#include <bit>

namespace ps2bp
{
	namespace
	{
		constexpr u64 P1 = 0x9E3779B185EBCA87ull, P2 = 0xC2B2AE3D27D4EB4Full, P3 = 0x165667B19E3779F9ull,
					  P4 = 0x85EBCA77C2B2AE63ull, P5 = 0x27D4EB2F165667C5ull;

		u64 rd(const u8* p, int n)
		{
			u64 v = 0;
			for (int i = 0; i < n; i++)
				v |= static_cast<u64>(p[i]) << (8 * i);
			return v;
		}
		u64 round1(u64 acc, u64 in) { return std::rotl(acc + in * P2, 31) * P1; }
		u64 merge(u64 h, u64 v) { return (h ^ round1(0, v)) * P1 + P4; }

		constexpr std::array<u32, 256> make_crc_table()
		{
			std::array<u32, 256> t{};
			for (u32 i = 0; i < 256; i++)
			{
				u32 c = i;
				for (int k = 0; k < 8; k++)
					c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				t[i] = c;
			}
			return t;
		}
		constexpr auto kCrc = make_crc_table();
	} // namespace

	u64 xxh64(std::span<const u8> data, u64 seed)
	{
		const u8* p = data.data();
		std::size_t left = data.size();
		u64 h;
		if (left >= 32)
		{
			u64 v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
			for (; left >= 32; p += 32, left -= 32)
			{
				v1 = round1(v1, rd(p, 8));
				v2 = round1(v2, rd(p + 8, 8));
				v3 = round1(v3, rd(p + 16, 8));
				v4 = round1(v4, rd(p + 24, 8));
			}
			h = std::rotl(v1, 1) + std::rotl(v2, 7) + std::rotl(v3, 12) + std::rotl(v4, 18);
			h = merge(merge(merge(merge(h, v1), v2), v3), v4);
		}
		else
			h = seed + P5;
		h += data.size();
		for (; left >= 8; p += 8, left -= 8)
			h = std::rotl(h ^ round1(0, rd(p, 8)), 27) * P1 + P4;
		if (left >= 4)
		{
			h = std::rotl(h ^ (rd(p, 4) * P1), 23) * P2 + P3;
			p += 4;
			left -= 4;
		}
		for (; left > 0; p++, left--)
			h = std::rotl(h ^ (*p * P5), 11) * P1;
		h = (h ^ (h >> 33)) * P2;
		h = (h ^ (h >> 29)) * P3;
		return h ^ (h >> 32);
	}

	u32 crc32(std::span<const u8> data, u32 crc)
	{
		crc = ~crc;
		for (u8 b : data)
			crc = kCrc[(crc ^ b) & 0xFF] ^ (crc >> 8);
		return ~crc;
	}

	void KeyBuilder::le(u64 v, int n)
	{
		for (int i = 0; i < n; i++)
			bytes_.push_back(static_cast<u8>(v >> (8 * i)));
	}
	KeyBuilder& KeyBuilder::add(u16 tag, u64 value)
	{
		le(tag, 2);
		le(8, 4);
		le(value, 8);
		return *this;
	}
	KeyBuilder& KeyBuilder::add(u16 tag, std::string_view text)
	{
		le(tag, 2);
		le(text.size(), 4);
		bytes_.insert(bytes_.end(), text.begin(), text.end());
		return *this;
	}

	u64 Fingerprint::value() const
	{
		return KeyBuilder{}
			.add(1, emulator_build)
			.add(2, u64{codegen_version})
			.add(3, cpu_features)
			.add(4, gpu_name)
			.add(5, gpu_driver)
			.add(6, game_serial)
			.add(7, u64{game_crc})
			.add(8, settings_hash)
			.hash();
	}
} // namespace ps2bp
