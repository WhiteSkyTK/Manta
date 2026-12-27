// SPDX-License-Identifier: GPL-3.0-or-later
// One persistent cache file: shaders, pipelines or VU code (see docs/04).
//
//   header  64 B : magic, format, kind, fingerprint, crc
//   record  32 B : magic, key_len, payload_len, last_used, crc | key | payload | pad to 8
//
// Any damage costs at most the damaged records: load() checks every CRC and
// searches for the next record after a bad one. save() writes a temporary file,
// syncs it and renames it, so a crash leaves the old file or the new one.
#pragma once
#include "ps2bp/types.h"
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps2bp
{
	enum class CacheKind : u32 { Shader = 1, Pipeline = 2, VuCode = 3 };

	class CacheFile
	{
	public:
		struct Config
		{
			std::filesystem::path path;
			CacheKind kind;
			u64 fingerprint;
			u64 byte_cap = 256ull << 20;
		};
		struct LoadResult
		{
			bool header_ok = false;
			std::size_t loaded = 0;
			std::size_t corrupt_regions = 0;
		};

		explicit CacheFile(Config cfg) : cfg_(std::move(cfg)) {}

		LoadResult load();
		// Compares the whole key, so a hash collision can never return the wrong
		// binary. A hit counts as a use for eviction. The span is valid until the
		// next put() or load().
		std::optional<std::span<const u8>> find(std::span<const u8> key);
		void put(std::span<const u8> key, std::span<const u8> payload);
		// Evicts least recently used records above byte_cap, then replaces the file.
		bool save();
		std::size_t size() const { return map_.size(); }

	private:
		struct Entry
		{
			std::vector<u8> payload;
			u64 last_used;
		};
		Config cfg_;
		u64 clock_ = 0;
		std::unordered_map<std::string, Entry> map_;
	};
} // namespace ps2bp
