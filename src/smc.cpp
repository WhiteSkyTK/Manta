// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps2bp/smc.h"
#include <algorithm>

namespace ps2bp
{
	SmcTracker::SmcTracker(u32 ram_size, u32 host_page, u32 max_faults, Host host)
		: page_(host_page), max_faults_(max_faults), host_(std::move(host)), groups_(ram_size / host_page)
	{
	}

	bool SmcTracker::kill_all(const std::vector<BlockId>& ids, BlockId running)
	{
		bool running_died = false;
		for (BlockId id : ids)
		{
			running_died |= id == running;
			remove_block(id);
		}
		return running_died;
	}

	void SmcTracker::remove_block(BlockId id)
	{
		const auto it = blocks_.find(id);
		if (it == blocks_.end())
			return;
		for (u32 g = it->second.begin / page_; g <= (it->second.end - 1) / page_; g++)
			groups_[g].blocks.erase(id);
		blocks_.erase(it);
		host_.kill(id);
	}

	bool SmcTracker::add_block(BlockId id, u32 offset, u32 size)
	{
		bool manual = false;
		for (u32 g = offset / page_; g <= (offset + size - 1) / page_; g++)
		{
			Group& grp = groups_[g];
			if (grp.mode == Mode::Untracked)
			{
				grp.mode = Mode::Protected;
				host_.protect(g * page_, page_, false);
			}
			manual |= grp.mode == Mode::Manual;
			grp.blocks.insert(id);
		}
		blocks_[id] = {offset, offset + size};
		return manual;
	}

	SmcTracker::FaultResult SmcTracker::on_write_fault(u32 offset, BlockId running)
	{
		const u32 g = offset / page_;
		if (g >= groups_.size() || groups_[g].mode != Mode::Protected)
			return {};
		Group& grp = groups_[g];
		const bool died = kill_all({grp.blocks.begin(), grp.blocks.end()}, running); // rules 1 and 2
		grp.mode = ++grp.faults > max_faults_ ? Mode::Manual : Mode::Untracked;
		host_.protect(g * page_, page_, true);
		return {true, died};
	}

	bool SmcTracker::on_external_write(u32 offset, u32 size, BlockId running)
	{
		if (size == 0)
			return false;
		std::vector<BlockId> hit;
		const u32 end = offset + size;
		for (u32 g = offset / page_; g <= (end - 1) / page_ && g < groups_.size(); g++)
			for (BlockId id : groups_[g].blocks)
				if (const Range r = blocks_.at(id); r.begin < end && offset < r.end)
					hit.push_back(id);
		return kill_all(hit, running); // remove_block ignores repeats
	}

	void BlockLinker::block_ready(BlockId id, u32 guest_pc)
	{
		by_pc_[guest_pc] = id;
		pc_of_[id] = guest_pc;
		if (const auto w = waiting_.find(guest_pc); w != waiting_.end())
			for (const auto& [site, owner] : w->second)
				patch_(site, id);
	}

	void BlockLinker::add_exit(BlockId from, u64 site, u32 target_pc)
	{
		exits_[from].push_back({site, target_pc});
		waiting_[target_pc][site] = from;
		const auto t = by_pc_.find(target_pc);
		patch_(site, t != by_pc_.end() ? t->second : kDispatcher);
	}

	void BlockLinker::block_killed(BlockId id)
	{
		// Drop this block's own exits first. A block that loops to itself would
		// otherwise have its dying code patched below.
		if (const auto e = exits_.find(id); e != exits_.end())
		{
			for (const Exit& x : e->second)
				if (const auto w = waiting_.find(x.target_pc); w != waiting_.end())
				{
					w->second.erase(x.site);
					if (w->second.empty())
						waiting_.erase(w);
				}
			exits_.erase(e);
		}
		if (const auto pc = pc_of_.find(id); pc != pc_of_.end())
		{
			// A newer block may already own this address. Then leave its links alone.
			if (const auto cur = by_pc_.find(pc->second); cur != by_pc_.end() && cur->second == id)
			{
				by_pc_.erase(cur);
				if (const auto w = waiting_.find(pc->second); w != waiting_.end())
					for (const auto& [site, owner] : w->second)
						patch_(site, kDispatcher);
			}
			pc_of_.erase(pc);
		}
	}
} // namespace ps2bp
