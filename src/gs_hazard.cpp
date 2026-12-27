// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps2bp/gs_hazard.h"
#include <algorithm>

namespace ps2bp::gs
{
	Rect page_size(Psm psm)
	{
		switch (psm)
		{
			case Psm::CT16: case Psm::CT16S: case Psm::Z16: case Psm::Z16S: return {0, 0, 64, 64};
			case Psm::T8: return {0, 0, 128, 64};
			case Psm::T4: return {0, 0, 128, 128};
			default: return {0, 0, 64, 32}; // 32/24-bit, and the formats kept in the top byte
		}
	}

	u32 used_bits(Psm psm)
	{
		switch (psm)
		{
			case Psm::CT24: case Psm::Z24: return 0x00FFFFFFu;
			case Psm::T8H: return 0xFF000000u;
			case Psm::T4HL: return 0x0F000000u;
			case Psm::T4HH: return 0xF0000000u;
			default: return 0xFFFFFFFFu;
		}
	}

	PageSet pages_touched(const Surface& s, const Rect& r)
	{
		PageSet out;
		if (r.empty())
			return out;
		const Rect pg = page_size(s.psm);
		const u32 per_row = std::max(1u, s.width64 * 64 / pg.x1);
		const u32 skew = s.block % kBlocksPerPage; // a base inside a page straddles two
		for (u32 y = r.y0 / pg.y1; y <= (r.y1 - 1) / pg.y1; y++)
			for (u32 x = r.x0 / pg.x1; x <= (r.x1 - 1) / pg.x1; x++)
			{
				const u32 page = s.block / kBlocksPerPage + y * per_row + x;
				out.set(page % kPages); // addresses wrap at 4 MB
				if (skew != 0)
					out.set((page + 1) % kPages);
			}
		return out;
	}

	PageSet pages_filled(const Surface& s, const Rect& r)
	{
		PageSet out;
		if (r.empty() || s.block % kBlocksPerPage != 0)
			return out;
		const Rect pg = page_size(s.psm);
		const u32 per_row = std::max(1u, s.width64 * 64 / pg.x1);
		for (u32 y = (r.y0 + pg.y1 - 1) / pg.y1; y < r.y1 / pg.y1; y++)
			for (u32 x = (r.x0 + pg.x1 - 1) / pg.x1; x < r.x1 / pg.x1; x++)
				out.set((s.block / kBlocksPerPage + y * per_row + x) % kPages);
		return out;
	}

	namespace
	{
		bool is_16bit(Psm p) { return p == Psm::CT16 || p == Psm::CT16S || p == Psm::Z16 || p == Psm::Z16S; }

		// FBMSK is written in 8888 layout. That matches memory only for 32/24-bit
		// frames, so a partly masked 16-bit frame counts as writing everything.
		u32 written_bits(const Draw& d)
		{
			if (is_16bit(d.frame.psm))
				return d.frame_mask == 0xFFFFFFFFu ? 0 : 0xFFFFFFFFu;
			return used_bits(d.frame.psm) & ~d.frame_mask;
		}

		// A page can be partly valid, so touching it does not prove coverage.
		bool covers(const Target& t, const Draw& d, const PageSet& tex)
		{
			const Rect &v = t.valid, &r = d.texels;
			if (t.surface == d.texture)
				return v.x0 <= r.x0 && v.y0 <= r.y0 && r.x1 <= v.x1 && r.y1 <= v.y1;
			return (tex & ~pages_filled(t.surface, v)).none();
		}
	} // namespace

	Decision resolve(const Draw& d, std::span<const Target> targets, std::span<const u64, kPages> cpu_written_at)
	{
		if (!d.textured || d.texels.empty())
			return {};
		const PageSet tex = pages_touched(d.texture, d.texels);
		const u32 tex_bits = used_bits(d.texture.psm);

		// 1. Which targets hold newer data than guest memory for these texels?
		struct Hit
		{
			const Target* t;
			PageSet newer;
			bool complete; // every texel comes from this target alone
		};
		std::vector<Hit> hits;
		for (const Target& t : targets)
		{
			const u32 bits = used_bits(t.surface.psm) & tex_bits;
			if (bits == 0)
				continue; // e.g. T8H reads alpha, which a CT24 target never wrote
			PageSet newer = pages_touched(t.surface, t.valid) & tex;
			for (u32 p = 0; p < kPages; p++)
				if (newer[p] && t.written_at <= cpu_written_at[p])
					newer.reset(p);
			if (newer.any())
				hits.push_back({&t, newer, bits == tex_bits && newer == tex && covers(t, d, tex)});
		}
		std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.t->written_at < b.t->written_at; });
		// Anything older than a complete source is invisible.
		for (std::size_t i = hits.size(); i-- > 0;)
			if (hits[i].complete)
			{
				hits.erase(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(i));
				break;
			}

		Decision out;
		for (const Hit& h : hits)
		{
			out.sources.push_back({h.t->id, h.newer});
			out.convert |= h.t->surface.psm != d.texture.psm;
		}

		// 2. Does this draw overwrite what it samples?
		const bool hits_frame = (written_bits(d) & tex_bits) != 0 && (pages_touched(d.frame, d.area) & tex).any();
		const bool hits_depth = d.depth_write && (used_bits(d.depth.psm) & tex_bits) != 0 &&
								(pages_touched(d.depth, d.area) & tex).any();
		if (hits_frame || hits_depth)
		{
			const bool same = d.texture == d.frame && d.texel_equals_pixel && !hits_depth;
			out.action = same ? Action::FramebufferFetch : Action::CopyThenSample;
			return out;
		}

		// 3. No feedback: pick the cheapest correct source.
		if (hits.empty())
			out.action = Action::FromMemory;
		else if (hits.size() == 1 && hits[0].complete)
			out.action = Action::SampleTarget;
		else
			out.action = Action::Compose;
		return out;
	}
} // namespace ps2bp::gs
