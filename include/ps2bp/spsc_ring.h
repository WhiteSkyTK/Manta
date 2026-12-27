// SPDX-License-Identifier: GPL-3.0-or-later
// Lock-free single-producer / single-consumer ring (EE -> VU1, EE -> GS).
//
// Ordering: the producer writes slots, then publishes head_ with release. The
// consumer reads head_ with acquire, so it sees every slot below it. tail_ is
// the mirror image. No seq_cst is needed while there is one of each.
#pragma once
#include "ps2bp/types.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <type_traits>

namespace ps2bp
{
	template <class T, std::size_t N>
	class SpscRing
	{
		static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
		static_assert(std::is_trivially_copyable_v<T>);

	public:
		// Producer only. All or nothing, so a GIF packet is never split.
		bool try_push(std::span<const T> items)
		{
			const std::size_t head = head_.load(std::memory_order_relaxed);
			if (N - (head - cached_tail_) < items.size())
			{
				cached_tail_ = tail_.load(std::memory_order_acquire);
				if (N - (head - cached_tail_) < items.size())
					return false;
			}
			for (std::size_t i = 0; i < items.size(); i++)
				slots_[(head + i) & (N - 1)] = items[i];
			head_.store(head + items.size(), std::memory_order_release);
			return true;
		}
		bool try_push(const T& item) { return try_push(std::span<const T>(&item, 1)); }

		// Consumer only. Returns how many items were copied out.
		std::size_t pop(std::span<T> out)
		{
			const std::size_t tail = tail_.load(std::memory_order_relaxed);
			if (cached_head_ == tail)
				cached_head_ = head_.load(std::memory_order_acquire);
			const std::size_t n = std::min(cached_head_ - tail, out.size());
			for (std::size_t i = 0; i < n; i++)
				out[i] = slots_[(tail + i) & (N - 1)];
			if (n != 0)
				tail_.store(tail + n, std::memory_order_release);
			return n;
		}

	private:
		// Indices only grow; they wrap at 2^64, which is unreachable.
		alignas(kCacheLine) std::atomic<std::size_t> head_{0};
		std::size_t cached_tail_ = 0; // producer's private copy
		alignas(kCacheLine) std::atomic<std::size_t> tail_{0};
		std::size_t cached_head_ = 0; // consumer's private copy
		alignas(kCacheLine) std::array<T, N> slots_{};
	};
} // namespace ps2bp
