// SPDX-License-Identifier: GPL-3.0-or-later
// Sustained-performance governor. It drops one step quickly when frames miss
// the budget and climbs back slowly, never while the phone is hot. That avoids
// the usual cycle: boost, heat up, throttle, stutter, cool down, repeat.
#pragma once
#include "ps2bp/types.h"
#include <algorithm>

namespace ps2bp
{
	enum class Thermal : u8 { Nominal, Fair, Serious, Critical }; // NSProcessInfoThermalState order

	struct FrameSample
	{
		float cpu_ms; // slowest of the EE, VU1 and GS threads
		float gpu_ms;
		Thermal thermal;
	};
	struct Levels
	{
		int gpu = 0; // 0 = best picture, each step lowers internal resolution
		int cpu = 0; // 0 = profile EE rate, each step lowers it by one notch
		bool operator==(const Levels&) const = default;
	};

	class Governor
	{
	public:
		struct Config
		{
			float budget_ms = 1000.0f / 59.94f; // 20 ms for PAL
			int max_gpu = 2, max_cpu = 2;
			int drop_after = 20; // consecutive missed frames
			int climb_after = 900; // consecutive easy frames, about 15 s
			float climb_below = 0.70f; // fraction of the budget
		};
		explicit Governor(Config c) : c_(c) {}

		Levels update(const FrameSample& s)
		{
			step(s.gpu_ms, s.thermal, c_.max_gpu, gpu_, now_.gpu);
			step(s.cpu_ms, s.thermal, c_.max_cpu, cpu_, now_.cpu);
			return now_;
		}

	private:
		struct Run
		{
			int over = 0, easy = 0;
		};
		void step(float ms, Thermal t, int max, Run& r, int& level) const
		{
			r.over = ms > c_.budget_ms ? r.over + 1 : 0;
			r.easy = ms < c_.budget_ms * c_.climb_below && t < Thermal::Serious ? r.easy + 1 : 0;
			// Critical means the OS is about to throttle, so react in half the time.
			const int limit = t == Thermal::Critical ? c_.drop_after / 2 : c_.drop_after;
			if (r.over >= limit && level < max)
			{
				level++;
				r = {};
			}
			else if (r.easy >= c_.climb_after && level > 0)
			{
				level--;
				r = {};
			}
		}
		Config c_;
		Run gpu_, cpu_;
		Levels now_;
	};
} // namespace ps2bp
