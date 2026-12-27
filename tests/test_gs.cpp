// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"
#include "ps2bp/gs_hazard.h"
#include <array>
#include <random>

using namespace ps2bp;
using namespace ps2bp::gs;

namespace
{
	constexpr Surface kFrame{0, 10, Psm::CT32}; // 640 wide at page 0
	constexpr Surface kDepth{32 * 150, 10, Psm::Z24};
	constexpr Rect kScreen{0, 0, 640, 448}; // 10 x 14 = 140 pages

	struct Scene
	{
		std::array<u64, kPages> cpu{};
		std::vector<Target> targets;
		Decision go(const Draw& d) { return resolve(d, targets, cpu); }
	};
	Draw textured(Surface tex, Rect texels)
	{
		Draw d;
		d.frame = kFrame;
		d.depth = kDepth;
		d.area = kScreen;
		d.textured = true;
		d.texture = tex;
		d.texels = texels;
		return d;
	}
} // namespace

TEST(gs_page_sets_match_a_per_pixel_walk)
{
	std::mt19937 rng(3);
	auto pick = [&](u32 n) { return static_cast<u32>(rng() % n); };
	const Psm all[] = {Psm::CT32, Psm::CT24, Psm::CT16, Psm::CT16S, Psm::T8, Psm::T4, Psm::T8H, Psm::Z32, Psm::Z16};
	for (int i = 0; i < 400; i++)
	{
		const Surface s{pick(kBlocks), 2 * (1 + pick(8)), all[pick(std::size(all))]};
		const u32 x = pick(300), y = pick(300);
		const Rect r{x, y, x + 1 + pick(200), y + 1 + pick(200)};
		const Rect pg = page_size(s.psm);
		std::array<u32, kPages> seen{};
		PageSet want;
		for (u32 py = r.y0; py < r.y1; py++)
			for (u32 px = r.x0; px < r.x1; px++)
			{
				const u32 logical = (py / pg.y1) * (s.width64 * 64 / pg.x1) + px / pg.x1;
				const u32 first = s.block + logical * kBlocksPerPage;
				want.set(first / kBlocksPerPage % kPages);
				want.set((first + kBlocksPerPage - 1) / kBlocksPerPage % kPages);
				seen[first / kBlocksPerPage % kPages]++;
			}
		CHECK(pages_touched(s, r) == want);
		const PageSet full = pages_filled(s, r);
		for (u32 p = 0; p < kPages; p++)
			if (full[p])
				CHECK(seen[p] >= pg.x1 * pg.y1);
	}
}

TEST(gs_plain_texture_comes_from_memory)
{
	Scene s;
	const auto d = s.go(textured({32 * 300, 4, Psm::T8}, {0, 0, 256, 256}));
	CHECK(d.action == Action::FromMemory && d.sources.empty());
	Draw flat;
	CHECK(s.go(flat).action == Action::NoTexture);
}

TEST(gs_old_target_is_sampled_directly)
{
	Scene s;
	const Surface bloom{32 * 300, 5, Psm::CT32};
	s.targets = {{7, bloom, {0, 0, 320, 224}, 10}};
	const auto d = s.go(textured(bloom, {0, 0, 320, 224}));
	CHECK(d.action == Action::SampleTarget && d.sources[0].id == 7 && !d.convert);
	// Same memory read as 8-bit: still the target, but the shader must convert.
	const auto c = s.go(textured({32 * 300, 10, Psm::T8}, {0, 0, 640, 448}));
	CHECK(c.convert && c.action == Action::SampleTarget);
}

TEST(gs_partly_valid_page_is_not_complete)
{
	Scene s;
	const Surface tex{32 * 300, 5, Psm::CT32};
	s.targets = {{7, tex, {0, 0, 320, 200}, 10}}; // 200 is not a multiple of 32
	CHECK(s.go(textured(tex, {0, 0, 320, 200})).action == Action::SampleTarget);
	CHECK(s.go(textured(tex, {0, 0, 320, 210})).action == Action::Compose); // same pages
}

TEST(gs_cpu_upload_beats_older_target)
{
	Scene s;
	const Surface tex{32 * 300, 5, Psm::CT32};
	s.targets = {{7, tex, {0, 0, 320, 64}, 10}};
	s.cpu.fill(11);
	CHECK(s.go(textured(tex, {0, 0, 320, 64})).action == Action::FromMemory);
	s.cpu.fill(0);
	s.cpu[300] = 11; // only the first page is newer in memory
	const auto d = s.go(textured(tex, {0, 0, 320, 64}));
	CHECK(d.action == Action::Compose && d.sources[0].pages.count() == 9 && !d.sources[0].pages[300]);
}

TEST(gs_newest_complete_target_hides_older_ones)
{
	Scene s;
	const Surface tex{32 * 300, 5, Psm::CT32};
	s.targets = {{1, tex, {0, 0, 320, 64}, 10}, {2, tex, {0, 0, 320, 64}, 20}, {3, tex, {0, 0, 64, 32}, 30}};
	const auto d = s.go(textured(tex, {0, 0, 320, 64}));
	CHECK(d.action == Action::Compose && d.sources.size() == 2 && d.sources[0].id == 2 && d.sources[1].id == 3);
}

TEST(gs_feedback)
{
	Scene s;
	s.targets = {{1, kFrame, kScreen, 5}};
	Draw d = textured(kFrame, kScreen);
	CHECK(s.go(d).action == Action::CopyThenSample);
	d.texel_equals_pixel = true;
	CHECK(s.go(d).action == Action::FramebufferFetch);
	d.texture.psm = Psm::T8; // reinterpreting the live frame always needs a copy
	CHECK(s.go(d).action == Action::CopyThenSample);
}

TEST(gs_depth_feedback_needs_a_copy)
{
	Scene s;
	s.targets = {{2, kDepth, kScreen, 5}};
	Draw d = textured({kDepth.block, 10, Psm::CT24}, kScreen);
	CHECK(s.go(d).action == Action::SampleTarget);
	d.depth_write = true;
	CHECK(s.go(d).action == Action::CopyThenSample);
}

TEST(gs_bit_planes_do_not_conflict)
{
	Scene s;
	Draw d = textured({0, 10, Psm::T8H}, kScreen); // texture in the frame's alpha byte
	d.frame.psm = Psm::CT24;
	CHECK(s.go(d).action == Action::FromMemory);
	d.frame.psm = Psm::CT32;
	CHECK(s.go(d).action == Action::CopyThenSample);
	d.frame_mask = 0xFF000000u; // alpha masked off: no conflict again
	CHECK(s.go(d).action == Action::FromMemory);
	d.frame.psm = Psm::CT16; // FBMSK does not map to memory bits here
	CHECK(s.go(d).action == Action::CopyThenSample);
}
