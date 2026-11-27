#include "FramePacer.h"

#include <Rush/MathCommon.h>

#include <math.h>

namespace Rush
{

void FramePacer::reset()
{
	for (Target& target : m_targets)
	{
		target = {};
	}

	m_anchorNs         = 0;
	m_budgetNs         = InitialBudgetNs;
	m_floorNs          = MinBudgetNs;
	m_lastFrameStartNs = 0;
	m_lastMissNs       = 0;
	m_slipNs           = 0;
	m_generation       = 0;
}

void FramePacer::addPresentTiming(u64 presentId, u64 presentedNs)
{
	m_anchorNs = presentedNs;

	const Target& target = m_targets[presentId % TargetCount];
	if (target.presentId != presentId || target.generation != m_generation || m_refreshNs == 0)
	{
		return;
	}

	if (presentedNs <= target.targetNs + m_refreshNs / 2)
	{
		m_budgetNs = max(m_floorNs, m_budgetNs - m_budgetNs / 64);
		m_floorNs  = m_floorNs > MinBudgetNs + FloorDecayNs ? m_floorNs - FloorDecayNs : MinBudgetNs;
		return;
	}

	m_slipNs = presentedNs - target.targetNs;
	++m_generation;

	if (m_lastMissNs != 0 && presentedNs - m_lastMissNs < MissClusterNs)
	{
		m_budgetNs = max(m_budgetNs, min(MaxBudgetNs, target.budgetNs + m_refreshNs / 4));
		m_floorNs  = m_budgetNs;
	}

	m_lastMissNs = presentedNs;
}

u64 FramePacer::scheduleNextFrame(u64 nowNs, u64 nextPresentId, u64 frameIntervalNs, bool vsync)
{
	if (!vsync || m_refreshNs == 0 || m_anchorNs == 0)
	{
		return limitRate(nowNs, frameIntervalNs);
	}

	const u64 intervalNs = refreshesPerFrame(frameIntervalNs) * m_refreshNs;

	u64 targetNs = nextRefreshAtOrAfter(nowNs + m_budgetNs);

	const Target& previous = m_targets[(nextPresentId - 1) % TargetCount];
	if (previous.presentId == nextPresentId - 1)
	{
		const u64 previousLandingNs = previous.targetNs + (previous.generation != m_generation ? m_slipNs : 0);
		targetNs                    = max(targetNs, snapToRefresh(previousLandingNs + intervalNs));
	}

	m_targets[nextPresentId % TargetCount] = {nextPresentId, targetNs, m_budgetNs, m_generation};
	m_lastFrameStartNs                     = targetNs - m_budgetNs;

	return m_lastFrameStartNs > nowNs ? m_lastFrameStartNs : 0;
}

u64 FramePacer::refreshesPerFrame(u64 frameIntervalNs) const
{
	if (m_refreshNs == 0)
	{
		return 1;
	}

	return max<u64>(1, u64(ceil(double(frameIntervalNs) / double(m_refreshNs) - 0.05)));
}

u64 FramePacer::limitRate(u64 nowNs, u64 frameIntervalNs)
{
	if (frameIntervalNs == 0)
	{
		m_lastFrameStartNs = nowNs;
		return 0;
	}

	u64 startNs = m_lastFrameStartNs + frameIntervalNs;
	if (m_lastFrameStartNs == 0 || startNs + frameIntervalNs < nowNs)
	{
		startNs = nowNs;
	}

	m_lastFrameStartNs = startNs;
	return startNs > nowNs ? startNs : 0;
}

u64 FramePacer::snapToRefresh(u64 timeNs) const
{
	const s64 offset = s64(timeNs - m_anchorNs);
	const s64 period = s64(m_refreshNs);
	const s64 slots  = offset >= 0 ? (offset + period / 2) / period : -((-offset + period / 2) / period);
	return u64(s64(m_anchorNs) + slots * period);
}

u64 FramePacer::nextRefreshAtOrAfter(u64 timeNs) const
{
	if (timeNs <= m_anchorNs)
	{
		return m_anchorNs;
	}

	const u64 slots = (timeNs - m_anchorNs + m_refreshNs - 1) / m_refreshNs;
	return m_anchorNs + slots * m_refreshNs;
}

} // namespace Rush
