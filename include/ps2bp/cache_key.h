// SPDX-License-Identifier: GPL-3.0-or-later
// Cache keys. Fields are appended one by one as (tag, size, little-endian
// value), never by hashing a struct: struct padding is indeterminate and would
// make equal states hash differently.
#pragma once
#include "ps2bp/types.h"
#include <span>
#include <string_view>
#include <vector>

namespace ps2bp
{
	u64 xxh64(std::span<const u8> data, u64 seed = 0);
	u32 crc32(std::span<const u8> data, u32 crc = 0);

	class KeyBuilder
	{
	public:
		KeyBuilder& add(u16 tag, u64 value);
		KeyBuilder& add(u16 tag, std::string_view text);
		std::span<const u8> bytes() const { return bytes_; }
		u64 hash() const { return xxh64(bytes_); }

	private:
		void le(u64 v, int n);
		std::vector<u8> bytes_;
	};

	// Everything that makes a cached binary unusable when it changes. A change
	// in any field gives a new fingerprint and the old file is ignored.
	struct Fingerprint
	{
		std::string_view emulator_build{}; // git hash, not a version name
		u32 codegen_version = 0; // bump when emitted code or shader text changes
		u64 cpu_features = 0; // HWCAP bits / sysctl feature bits
		std::string_view gpu_name{};
		std::string_view gpu_driver{}; // VkPhysicalDeviceProperties / OS build on Apple
		std::string_view game_serial{};
		u32 game_crc = 0;
		u64 settings_hash = 0; // only settings that change generated output
		u64 value() const;
	};
} // namespace ps2bp
