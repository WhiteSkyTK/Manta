// SPDX-License-Identifier: GPL-3.0-or-later
// GPU -> CPU copies without a stall. A copy is recorded when a draw finishes a
// region the game is known to read; the game's read then finds it ready.
// "Timeline" is a Vulkan timeline semaphore or MTLSharedEvent value.
#pragma once
#include "ps2bp/types.h"
#include <array>
#include <optional>

namespace ps2bp
{
	template <std::size_t N>
	class ReadbackRing
	{
	public:
		enum class Status : u8
		{
			Ready, // current data
			Stale, // older data, and the profile allows it
			Wait, // wait for `timeline`, then ask again
			Missing, // no copy was recorded: submit one, then wait
		};
		struct Lookup
		{
			Status status;
			std::size_t slot = 0;
			u64 timeline = 0;
		};

		// `content` is the serial of the last GPU write to the region. Returns the
		// staging slot to copy into, or nothing while every slot is in flight.
		std::optional<std::size_t> schedule(u64 region, u64 content, u64 timeline, u64 completed)
		{
			std::optional<std::size_t> best;
			for (std::size_t i = 0; i < N; i++)
			{
				if (slots_[i].timeline > completed)
					continue; // the GPU may still write it
				if (!best || slots_[i].timeline < slots_[*best].timeline)
					best = i;
			}
			if (best)
				slots_[*best] = {region, content, timeline};
			return best;
		}

		// `max_age` is how many content serials behind is acceptable. 0 = exact.
		Lookup find(u64 region, u64 content, u64 completed, u64 max_age) const
		{
			std::optional<std::size_t> done, pending;
			for (std::size_t i = 0; i < N; i++)
			{
				const Slot& s = slots_[i];
				if (s.timeline == 0 || s.region != region)
					continue;
				auto& pick = s.timeline <= completed ? done : pending;
				if (!pick || s.content > slots_[*pick].content)
					pick = i;
			}
			if (done && slots_[*done].content == content)
				return {Status::Ready, *done, slots_[*done].timeline};
			if (done && content - slots_[*done].content <= max_age)
				return {Status::Stale, *done, slots_[*done].timeline};
			if (pending && content - slots_[*pending].content <= max_age)
				return {Status::Wait, *pending, slots_[*pending].timeline};
			return {Status::Missing};
		}

	private:
		struct Slot
		{
			u64 region = 0, content = 0, timeline = 0; // timeline 0 = never used
		};
		std::array<Slot, N> slots_{};
	};
} // namespace ps2bp
