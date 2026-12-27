// SPDX-License-Identifier: GPL-3.0-or-later
// W^X code memory: no address is ever writable and executable at once.
//   Linux/Android: one memfd mapped twice, as RX and as RW.
//   macOS (Apple silicon): MAP_JIT with a per-thread write switch.
// iOS is not implemented here, because this repo cannot test it on a device.
// docs/02 describes the sequence and points to a working implementation.
#pragma once
#include "ps2bp/types.h"
#include <span>

namespace ps2bp
{
	class JitMemory
	{
	public:
		explicit JitMemory(std::size_t bytes); // rounded up to the host page size
		~JitMemory();
		JitMemory(const JitMemory&) = delete;
		JitMemory& operator=(const JitMemory&) = delete;

		bool ok() const { return rx_ != nullptr; }
		const u8* rx() const { return rx_; }
		std::size_t size() const { return size_; }
		// Copies code in and makes it visible to instruction fetch. A thread that
		// is already inside this range still needs a context sync (ISB) to see it.
		bool write(std::size_t offset, std::span<const u8> code);

	private:
		u8* rx_ = nullptr;
		u8* rw_ = nullptr;
		std::size_t size_ = 0;
	};
} // namespace ps2bp
