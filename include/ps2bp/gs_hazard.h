// SPDX-License-Identifier: GPL-3.0-or-later
// Render-target hazard resolver. GS memory is 4 MB = 512 pages of 8 KB, and a
// page covers a different pixel area in each format. The same bytes can be a
// frame buffer, a depth buffer, a texture and a palette in one frame, so
// overlap is decided on pages *and* on the bits each format uses.
#pragma once
#include "ps2bp/types.h"
#include <bitset>
#include <span>
#include <vector>

namespace ps2bp::gs
{
	inline constexpr u32 kPages = 512, kBlocksPerPage = 32, kBlocks = kPages * kBlocksPerPage;
	using PageSet = std::bitset<kPages>;

	// Values are the GS PSM register encodings.
	enum class Psm : u8
	{
		CT32 = 0x00, CT24 = 0x01, CT16 = 0x02, CT16S = 0x0A,
		T8 = 0x13, T4 = 0x14, T8H = 0x1B, T4HL = 0x24, T4HH = 0x2C,
		Z32 = 0x30, Z24 = 0x31, Z16 = 0x32, Z16S = 0x3A,
	};
	struct Rect
	{
		u32 x0, y0, x1, y1; // half-open
		bool empty() const { return x0 >= x1 || y0 >= y1; }
		bool operator==(const Rect&) const = default;
	};
	struct Surface
	{
		u32 block; // TBP0 / CBP units (256 B). FBP and ZBP are pages: multiply by 32.
		u32 width64; // TBW / FBW units of 64 pixels
		Psm psm;
		bool operator==(const Surface&) const = default;
	};

	Rect page_size(Psm psm); // x1 = width, y1 = height
	u32 used_bits(Psm psm); // which bits of each 32-bit word the format touches
	PageSet pages_touched(const Surface& s, const Rect& r); // at least one pixel
	PageSet pages_filled(const Surface& s, const Rect& r); // every pixel, may under-report

	struct Target // a host image that caches part of GS memory
	{
		u32 id;
		Surface surface;
		Rect valid;
		u64 written_at; // draw serial of its last GPU write
	};
	struct Draw
	{
		Surface frame;
		u32 frame_mask = 0; // FBMSK: a set bit is NOT written
		Surface depth;
		bool depth_write = false;
		Rect area; // scissored draw bounds
		bool textured = false;
		Surface texture;
		Rect texels; // sampled bounds, including the filter footprint
		bool texel_equals_pixel = false; // every pixel samples its own position
	};

	enum class Action : u8
	{
		NoTexture,
		FromMemory, // decode guest memory through the texture cache
		SampleTarget, // bind the single source directly
		Compose, // guest memory first, then every source in order, into a temporary
		FramebufferFetch, // read the current pixel in the shader, no pass break
		CopyThenSample, // copy the texel bounds out first; ends the render pass
	};
	struct Source
	{
		u32 id;
		PageSet pages; // take only these from it: guest memory is newer elsewhere
	};
	struct Decision
	{
		Action action = Action::NoTexture;
		bool convert = false; // a source has another format than the texture
		std::vector<Source> sources; // oldest first
	};

	// `cpu_written_at` holds, per page, the serial of the last upload or local copy.
	Decision resolve(const Draw& draw, std::span<const Target> targets, std::span<const u64, kPages> cpu_written_at);
} // namespace ps2bp::gs
