// SPDX-License-Identifier: GPL-3.0-or-later
// Property test: whatever the guest writes, no block may run stale code.
#include "check.h"
#include "ps2bp/smc.h"
#include <map>
#include <random>

using namespace ps2bp;

namespace
{
	struct Machine
	{
		struct Block
		{
			u32 off, size;
			bool manual;
			std::vector<u8> source;
		};
		static constexpr u32 kRam = 256 * 1024;
		u32 page;
		std::vector<u8> ram = std::vector<u8>(kRam);
		std::vector<bool> writable;
		std::map<BlockId, Block> live;
		SmcTracker smc;
		BlockId next = 1;
		u32 faults = 0;

		explicit Machine(u32 host_page)
			: page(host_page), writable(kRam / host_page, true),
			  smc(kRam, host_page, 3,
				  {[this](u32 off, u32 size, bool w) {
					   CHECK(off % page == 0 && size == page);
					   writable[off / page] = w;
				   },
					  [this](BlockId id) { CHECK(live.erase(id) == 1); }})
		{
		}
		BlockId compile(u32 off, u32 size)
		{
			const BlockId id = next++;
			const bool manual = smc.add_block(id, off, size);
			live[id] = {off, size, manual, {ram.begin() + off, ram.begin() + off + size}};
			return id;
		}
		void guest_store(u32 off, u8 v)
		{
			if (!writable[off / page])
			{
				faults++;
				CHECK(smc.on_write_fault(off, 0).handled);
				CHECK(writable[off / page]);
			}
			ram[off] = v;
		}
		void dma(u32 off, u32 size, u8 v)
		{
			for (u32 i = 0; i < size; i++)
				ram[off + i] = v;
			smc.on_external_write(off, size, 0);
		}
		void check_no_stale_block()
		{
			for (const auto& [id, b] : live)
				if (!b.manual)
					CHECK(std::equal(b.source.begin(), b.source.end(), ram.begin() + b.off));
		}
	};

	void fuzz(u32 host_page)
	{
		std::mt19937 rng(host_page);
		auto pick = [&](u32 n) { return static_cast<u32>(rng() % n); };
		Machine m(host_page);
		for (int i = 0; i < 20000; i++)
		{
			const u32 off = pick(Machine::kRam - 9000) & ~3u;
			switch (pick(4))
			{
				case 0:
				case 1: m.compile(off, 4 + (pick(64) + (pick(20) == 0 ? 1100 : 0)) * 4); break; // some span pages
				case 2: m.guest_store(off, static_cast<u8>(rng())); break;
				case 3: m.dma(off, 1 + pick(200), static_cast<u8>(rng())); break;
			}
			if (i % 50 == 0)
				m.check_no_stale_block();
		}
		m.check_no_stale_block();
		CHECK(m.faults > 0);
	}
} // namespace

TEST(smc_never_runs_stale_code_4k) { fuzz(4096); }
TEST(smc_never_runs_stale_code_16k) { fuzz(16384); }

TEST(smc_16k_fault_kills_neighbouring_guest_pages)
{
	Machine m(16384);
	m.compile(0x0000, 64); // guest page 0
	m.compile(0x3000, 64); // guest page 3, same 16 KB host page
	m.compile(0x4000, 64); // next host page
	m.guest_store(0x1000, 1);
	CHECK(m.live.size() == 1 && m.live.begin()->second.off == 0x4000);
}

TEST(smc_hot_page_becomes_manual_and_stops_faulting)
{
	Machine m(16384);
	for (int i = 0; i < 100; i++)
	{
		m.compile(0x0100, 32);
		m.guest_store(0x2000, static_cast<u8>(i));
	}
	CHECK(m.faults == 4); // max_faults 3, then one more turns it manual
	CHECK(m.live.rbegin()->second.manual);
}

TEST(smc_reports_running_block)
{
	Machine m(4096);
	const BlockId id = m.compile(0x0100, 32);
	const auto r = m.smc.on_write_fault(0x0800, id);
	CHECK(r.handled && r.running_block_died);
	CHECK(!m.smc.on_write_fault(0x0800, id).handled); // not ours any more
}

TEST(linker_always_targets_the_newest_live_block)
{
	struct Exit
	{
		u64 site;
		u32 target_pc;
	};
	std::map<u64, BlockId> code; // site -> current branch target
	std::map<BlockId, std::vector<Exit>> live;
	std::map<BlockId, u32> pc_of;
	std::map<u32, BlockId> newest;
	u64 next_site = 1;
	bool patched_dead_code = false;
	BlockLinker link([&](u64 site, BlockId t) {
		patched_dead_code |= code.count(site) == 0; // that memory may be reused by now
		code[site] = t;
	});
	std::mt19937 rng(7);
	auto pick = [&](u32 n) { return static_cast<u32>(rng() % n); };
	BlockId next = 1;
	for (int i = 0; i < 20000; i++)
	{
		if (pick(3) != 0 || live.empty())
		{
			const BlockId id = next++;
			const u32 pc = pick(40);
			pc_of[id] = pc;
			newest[pc] = id;
			live[id] = {};
			link.block_ready(id, pc);
			for (int k = 0; k < 2; k++)
			{
				const Exit e{next_site++, pick(40)};
				live[id].push_back(e);
				code[e.site] = BlockLinker::kDispatcher;
				link.add_exit(id, e.site, e.target_pc);
			}
		}
		else
		{
			auto it = live.begin();
			std::advance(it, pick(static_cast<u32>(live.size())));
			const BlockId id = it->first;
			for (const Exit& e : it->second)
				code.erase(e.site);
			live.erase(it);
			if (newest[pc_of[id]] == id)
				newest.erase(pc_of[id]);
			link.block_killed(id);
		}
		if (i % 20 == 0)
			for (const auto& [id, exits] : live)
				for (const Exit& e : exits)
				{
					const auto t = newest.find(e.target_pc);
					CHECK(code.at(e.site) == (t == newest.end() ? BlockLinker::kDispatcher : t->second));
				}
	}
	CHECK(!patched_dead_code);
}
