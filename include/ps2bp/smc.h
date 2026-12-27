// SPDX-License-Identifier: GPL-3.0-or-later
// Self-modifying code (SMC) tracking and block linking. EE thread only.
//
// The guest page is 4 KB, but the host page is 16 KB on iOS and on some Android
// devices. Protection therefore works on a *group*: every guest page that
// shares a host page. Two rules follow, and both are easy to miss:
//   1. A write fault makes the whole group writable, so every block in the
//      group must die, not only blocks on the page that was written.
//   2. When a group falls back to manual checks, blocks compiled earlier in the
//      group have no entry check, so they must die as well.
#pragma once
#include "ps2bp/types.h"
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ps2bp
{
	using BlockId = u32;

	class SmcTracker
	{
	public:
		struct Host
		{
			// Protect or unprotect [offset, offset + size) of guest RAM.
			std::function<void(u32 offset, u32 size, bool writable)> protect;
			// Remove the block from the lookup table and unlink it. Do not reuse
			// its code memory until the EE thread has left JIT code.
			std::function<void(BlockId)> kill;
		};
		struct FaultResult
		{
			bool handled = false; // false: not ours, pass it to the next handler
			bool running_block_died = false; // leave the block after this store
		};

		SmcTracker(u32 ram_size, u32 host_page, u32 max_faults, Host host);

		// Call before translating. True: emit an entry check that compares the
		// source words. Protecting first closes the gap between read and guard.
		bool add_block(BlockId id, u32 offset, u32 size);
		// From the SIGSEGV/SIGBUS (or Mach exception) path.
		FaultResult on_write_fault(u32 offset, BlockId running);
		// For writes that bypass protection: DMA, IOP and HLE through the host's
		// own mapping. Call after the write, before guest code runs again.
		bool on_external_write(u32 offset, u32 size, BlockId running);
		// A manual entry check failed, or the code cache was reset.
		void remove_block(BlockId id);

	private:
		enum class Mode : u8 { Untracked, Protected, Manual };
		struct Range
		{
			u32 begin, end;
		};
		struct Group
		{
			Mode mode = Mode::Untracked;
			u32 faults = 0;
			std::unordered_set<BlockId> blocks;
		};
		bool kill_all(const std::vector<BlockId>& ids, BlockId running);

		u32 page_, max_faults_;
		Host host_;
		std::vector<Group> groups_;
		std::unordered_map<BlockId, Range> blocks_;
	};

	// Direct branches between blocks. `patch(site, target)` rewrites one B
	// instruction; ARM64 allows that single-word change while other cores run it.
	class BlockLinker
	{
	public:
		static constexpr BlockId kDispatcher = 0;
		using Patch = std::function<void(u64 site, BlockId target)>;
		explicit BlockLinker(Patch patch) : patch_(std::move(patch)) {}

		void block_ready(BlockId id, u32 guest_pc);
		void add_exit(BlockId from, u64 site, u32 target_pc);
		void block_killed(BlockId id);

	private:
		struct Exit
		{
			u64 site;
			u32 target_pc;
		};
		Patch patch_;
		std::unordered_map<u32, BlockId> by_pc_;
		std::unordered_map<BlockId, u32> pc_of_;
		std::unordered_map<BlockId, std::vector<Exit>> exits_;
		std::unordered_map<u32, std::unordered_map<u64, BlockId>> waiting_; // target pc -> site -> owner
	};
} // namespace ps2bp
