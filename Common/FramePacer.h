#pragma once

#include <Rush/Rush.h>

namespace Rush
{

class FramePacer
{
public:
	void reset();

	void setRefresh(u64 refreshNs) { m_refreshNs = refreshNs; }
	void addPresentTiming(u64 presentId, u64 presentedNs);

	u64 scheduleNextFrame(u64 nowNs, u64 nextPresentId, u64 frameIntervalNs, bool vsync);

	u64 refreshesPerFrame(u64 frameIntervalNs) const;
	u64 budgetNs() const { return m_budgetNs; }

private:
	struct Target
	{
		u64 presentId  = 0;
		u64 targetNs   = 0;
		u64 budgetNs   = 0;
		u32 generation = 0;
	};

	static constexpr u32 TargetCount     = 64;
	static constexpr u64 MinBudgetNs     = 1'000'000;
	static constexpr u64 InitialBudgetNs = 10'000'000;
	static constexpr u64 MaxBudgetNs     = 100'000'000;
	static constexpr u64 FloorDecayNs    = 100;
	static constexpr u64 MissClusterNs   = 1'000'000'000;

	u64 limitRate(u64 nowNs, u64 frameIntervalNs);
	u64 snapToRefresh(u64 timeNs) const;
	u64 nextRefreshAtOrAfter(u64 timeNs) const;

	Target m_targets[TargetCount];
	u64    m_refreshNs        = 0;
	u64    m_anchorNs         = 0;
	u64    m_budgetNs         = InitialBudgetNs;
	u64    m_floorNs          = MinBudgetNs;
	u64    m_lastFrameStartNs = 0;
	u64    m_lastMissNs       = 0;
	u64    m_slipNs           = 0;
	u32    m_generation       = 0;
};

} // namespace Rush
