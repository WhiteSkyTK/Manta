// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps2bp/cache_file.h"
#include "ps2bp/cache_key.h"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <unistd.h>

namespace ps2bp
{
	namespace
	{
		constexpr u64 kFileMagic = 0x3148434350325350ull; // "PS2PCCH1"
		constexpr u32 kRecMagic = 0x44434552u; // "RECD"
		constexpr u32 kFormat = 1;
		constexpr std::size_t kHeader = 64, kRec = 32;
		constexpr u32 kMaxKey = 64u << 10, kMaxPayload = 64u << 20;

		u64 get(std::span<const u8> b, std::size_t at, int n)
		{
			u64 v = 0;
			for (int i = 0; i < n; i++)
				v |= static_cast<u64>(b[at + i]) << (8 * i);
			return v;
		}
		void set(std::vector<u8>& b, std::size_t at, u64 v, int n)
		{
			for (int i = 0; i < n; i++)
				b[at + i] = static_cast<u8>(v >> (8 * i));
		}
		std::size_t record_bytes(std::size_t key, std::size_t payload) { return (kRec + key + payload + 7) & ~std::size_t{7}; }

		// The CRC covers the lengths and the use counter as well as the data.
		u32 record_crc(std::span<const u8> rec, std::size_t key, std::size_t payload)
		{
			return crc32(rec.subspan(kRec, key + payload), crc32(rec.subspan(0, 24)));
		}

		bool write_all(int fd, std::span<const u8> d)
		{
			while (!d.empty())
			{
				const ssize_t n = ::write(fd, d.data(), d.size());
				if (n < 0 && errno == EINTR)
					continue;
				if (n <= 0)
					return false;
				d = d.subspan(static_cast<std::size_t>(n));
			}
			return true;
		}
		bool sync_fd(int fd)
		{
#if defined(__APPLE__)
			if (::fcntl(fd, F_FULLFSYNC) == 0) // fsync alone leaves data in the drive cache
				return true;
#endif
			return ::fsync(fd) == 0;
		}
	} // namespace

	CacheFile::LoadResult CacheFile::load()
	{
		LoadResult r;
		map_.clear();
		clock_ = 0;
		std::ifstream in(cfg_.path, std::ios::binary);
		if (!in)
			return r;
		const std::vector<u8> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		const std::span<const u8> f(file);
		if (f.size() < kHeader || get(f, 0, 8) != kFileMagic || get(f, 8, 4) != kFormat ||
			get(f, 12, 4) != static_cast<u32>(cfg_.kind) || get(f, 16, 8) != cfg_.fingerprint ||
			get(f, 24, 4) != crc32(f.subspan(0, 24)))
			return r;
		r.header_ok = true;

		bool in_damage = false;
		for (std::size_t at = kHeader; at + kRec <= f.size();)
		{
			const auto rec = f.subspan(at);
			const u64 key = get(rec, 4, 4), payload = get(rec, 8, 4);
			const bool ok = get(rec, 0, 4) == kRecMagic && key <= kMaxKey && payload <= kMaxPayload &&
							kRec + key + payload <= rec.size() && get(rec, 24, 4) == record_crc(rec, key, payload);
			if (!ok)
			{
				r.corrupt_regions += !in_damage;
				in_damage = true;
				at += 8; // records are 8-aligned, so this finds the next good one
				continue;
			}
			in_damage = false;
			const u64 used = get(rec, 16, 8);
			clock_ = std::max(clock_, used);
			const auto k = rec.subspan(kRec, key), p = rec.subspan(kRec + key, payload);
			map_[std::string(k.begin(), k.end())] = Entry{{p.begin(), p.end()}, used};
			at += record_bytes(key, payload);
		}
		r.loaded = map_.size();
		return r;
	}

	std::optional<std::span<const u8>> CacheFile::find(std::span<const u8> key)
	{
		const auto it = map_.find(std::string(key.begin(), key.end()));
		if (it == map_.end())
			return std::nullopt;
		it->second.last_used = ++clock_;
		return std::span<const u8>(it->second.payload);
	}

	void CacheFile::put(std::span<const u8> key, std::span<const u8> payload)
	{
		if (key.size() > kMaxKey || payload.size() > kMaxPayload)
			return; // not cacheable: the caller compiles it again next time
		map_[std::string(key.begin(), key.end())] = Entry{{payload.begin(), payload.end()}, ++clock_};
	}

	bool CacheFile::save()
	{
		std::vector<decltype(map_)::const_iterator> order;
		order.reserve(map_.size());
		for (auto it = map_.cbegin(); it != map_.cend(); ++it)
			order.push_back(it);
		std::sort(order.begin(), order.end(), [](auto a, auto b) { return a->second.last_used > b->second.last_used; });

		std::vector<u8> out(kHeader, 0);
		set(out, 0, kFileMagic, 8);
		set(out, 8, kFormat, 4);
		set(out, 12, static_cast<u32>(cfg_.kind), 4);
		set(out, 16, cfg_.fingerprint, 8);
		set(out, 24, crc32(std::span<const u8>(out).subspan(0, 24)), 4);

		std::size_t kept = 0;
		for (; kept < order.size(); kept++)
		{
			const auto& [key, e] = *order[kept];
			const std::size_t n = record_bytes(key.size(), e.payload.size()), at = out.size();
			if (at + n > cfg_.byte_cap)
				break;
			out.resize(at + n, 0);
			set(out, at, kRecMagic, 4);
			set(out, at + 4, key.size(), 4);
			set(out, at + 8, e.payload.size(), 4);
			set(out, at + 16, e.last_used, 8);
			std::copy(key.begin(), key.end(), out.begin() + static_cast<std::ptrdiff_t>(at + kRec));
			std::copy(e.payload.begin(), e.payload.end(), out.begin() + static_cast<std::ptrdiff_t>(at + kRec + key.size()));
			set(out, at + 24, record_crc(std::span<const u8>(out).subspan(at), key.size(), e.payload.size()), 4);
		}

		const std::string tmp = cfg_.path.string() + ".tmp." + std::to_string(::getpid());
		const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		if (fd < 0)
			return false;
		const bool written = write_all(fd, out) && sync_fd(fd);
		const bool closed = ::close(fd) == 0;
		if (!written || !closed || ::rename(tmp.c_str(), cfg_.path.c_str()) != 0)
		{
			::unlink(tmp.c_str());
			return false;
		}
		// Make the rename itself durable. The data is already safe if this fails.
		const auto dir = cfg_.path.has_parent_path() ? cfg_.path.parent_path() : std::filesystem::path(".");
		if (const int dfd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC); dfd >= 0)
		{
			sync_fd(dfd);
			::close(dfd);
		}
		for (std::size_t i = kept; i < order.size(); i++)
			map_.erase(order[i]);
		return true;
	}
} // namespace ps2bp
