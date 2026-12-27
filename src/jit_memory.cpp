// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "ps2bp/jit_memory.h"
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#endif

namespace ps2bp
{
	JitMemory::JitMemory(std::size_t bytes)
	{
		// 4 KB or 16 KB: never assume.
		const std::size_t page = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
		size_ = (bytes + page - 1) / page * page;
#if defined(__linux__)
		const int fd = ::memfd_create("ps2bp-jit", MFD_CLOEXEC);
		if (fd < 0)
			return;
		if (::ftruncate(fd, static_cast<off_t>(size_)) == 0)
		{
			void* rx = ::mmap(nullptr, size_, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
			void* rw = ::mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
			if (rx != MAP_FAILED && rw != MAP_FAILED)
			{
				rx_ = static_cast<u8*>(rx);
				rw_ = static_cast<u8*>(rw);
			}
			else
			{
				if (rx != MAP_FAILED)
					::munmap(rx, size_);
				if (rw != MAP_FAILED)
					::munmap(rw, size_);
			}
		}
		::close(fd); // the mappings keep the memory alive
#elif defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
		void* p = ::mmap(nullptr, size_, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
		if (p != MAP_FAILED)
			rx_ = rw_ = static_cast<u8*>(p);
#endif
	}

	JitMemory::~JitMemory()
	{
		if (rw_ != nullptr && rw_ != rx_)
			::munmap(rw_, size_);
		if (rx_ != nullptr)
			::munmap(rx_, size_);
	}

	bool JitMemory::write(std::size_t offset, std::span<const u8> code)
	{
		if (!ok() || offset > size_ || code.size() > size_ - offset)
			return false;
#if defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
		::pthread_jit_write_protect_np(0);
		std::memcpy(rw_ + offset, code.data(), code.size());
		::pthread_jit_write_protect_np(1);
		::sys_icache_invalidate(rx_ + offset, code.size());
#else
		std::memcpy(rw_ + offset, code.data(), code.size());
		// Use the RX address: that is the alias the CPU fetches from.
		char* const b = reinterpret_cast<char*>(rx_ + offset);
		__builtin___clear_cache(b, b + code.size());
#endif
		return true;
	}
} // namespace ps2bp
