#include <Rush/GfxBitmapFont.h>
#include <Rush/GfxDevice.h>
#include <Rush/GfxPrimitiveBatch.h>
#include <Rush/Platform.h>
#include <Rush/UtilLog.h>
#include <Rush/UtilTimer.h>
#include <Rush/Window.h>

#include <Common/ExampleApp.h>
#include <Common/LineGraph.h>

#include <math.h>
#include <stdio.h>

namespace
{

const char* presentStageName(GfxPresentStage stage)
{
	switch (stage)
	{
	case GfxPresentStage::QueueEnd: return "queue end";
	case GfxPresentStage::Dequeued: return "dequeued";
	case GfxPresentStage::FirstPixelOut: return "first pixel out";
	case GfxPresentStage::FirstPixelVisible: return "first pixel visible";
	default: return "unsupported";
	}
}

float nsToMs(u64 ns)
{
	return float(double(ns) * 1e-6);
}

} // namespace

class VSyncApp : public ExampleApp
{
public:
	VSyncApp()
	{
		m_lastFrameStartNs = Timer::nowNs();

		m_frameSeries           = m_frameGraph.addSeries("CPU frame", ColorRGBA8(255, 192, 64));
		m_displayIntervalSeries = m_frameGraph.addSeries("Display interval", ColorRGBA8(64, 224, 224));
		m_presentLatencySeries  = m_frameGraph.addSeries("Present latency", ColorRGBA8(192, 128, 255));
		m_displayWaitSeries     = m_frameGraph.addSeries("Display wait", ColorRGBA8(255, 96, 160));
		m_gpuTimeSeries         = m_frameGraph.addSeries("GPU time", ColorRGBA8(200, 220, 80));
		m_gpuBusySeries         = m_frameGraph.addSeries("GPU busy", ColorRGBA8(64, 160, 255));

		m_refreshLine = m_frameGraph.addReferenceLine(DefaultRefreshMs, ColorRGBA8(64, 192, 64), "60 Hz");
	}

	void onUpdate() override
	{
		const u64 frameStartNs = Timer::nowNs();
		const u64 deltaNs      = frameStartNs - m_lastFrameStartNs;
		m_lastFrameStartNs     = frameStartNs;

		const u64 displayWaitNs = Gfx_Stats().displayWaitNs;
		Gfx_ResetStats();

		recordPresentStart(frameStartNs);
		updateDisplayTiming();
		readPresentTimings();
		readGpuTimings();

		m_frameGraph.addSample(m_frameSeries, nsToMs(deltaNs));
		m_frameGraph.addSample(m_displayWaitSeries, nsToMs(displayWaitNs));

		const double expectedFrameMs = m_presentInterval * (m_refreshNs ? double(m_refreshNs) * 1e-6 : DefaultRefreshMs);
		const double deltaMs         = double(deltaNs) * 1e-6;
		if (m_presentInterval != 0 && deltaMs > expectedFrameMs * 1.05)
		{
			Log::message("Long frame time: %f ms", deltaMs);
		}

		auto window = m_window;
		auto ctx    = Platform_GetGfxContext();

		GfxPassDesc passDesc;
		passDesc.flags          = GfxPassFlags::ClearAll;
		passDesc.clearColors[0] = ColorRGBA8(11, 22, 33);
		Gfx_BeginPass(ctx, passDesc);

		Gfx_SetViewport(ctx, GfxViewport(window->getFramebufferSize()));
		Gfx_SetScissorRect(ctx, window->getFramebufferSize());

		m_prim->begin2D(window->getSize());

		const Vec2   windowSize = window->getSizeFloat();
		m_scrollX += m_sampleSpacing;

		const float checkerSize    = 64.0f;
		const float checkerOffset  = float(fmod(m_scrollX, 2.0 * checkerSize));
		const u32   checkerColumns = u32(windowSize.x / checkerSize) + 3;
		const u32   checkerRows    = u32(windowSize.y / checkerSize) + 1;
		for (u32 row = 0; row < checkerRows; ++row)
		{
			for (u32 column = row & 1; column < checkerColumns; column += 2)
			{
				const float x = float(column) * checkerSize - checkerOffset;
				const float y = float(row) * checkerSize;
				m_prim->drawRect(Box2(x, y, x + checkerSize, y + checkerSize), ColorRGBA8(18, 30, 42));
			}
		}

		const float posX = windowSize.x - float(fmod(m_scrollX, double(windowSize.x)));
		const float size = max(1.0f, windowSize.x * 0.01f);
		m_prim->drawRect(Box2(posX - size, 0, posX + size, windowSize.y), ColorRGBA8(128, 128, 255));

		m_font->setScale(2.0f);
		char str[1024];
		snprintf(str, sizeof(str), "Frame: %d", m_frameCounter);
		m_font->draw(m_prim, Vec2(floorf(posX - 50.0f), floorf(windowSize.y * 0.5f)), str);

		const Box2 safeArea = m_window->getSafeArea();

		m_font->setScale(1.0f);
		drawStatusText(safeArea.m_min + Vec2(10.0f));

		const float graphHeight = safeArea.height() * 0.4f;
		const Box2 graphRect(safeArea.m_min.x + 10.0f, safeArea.m_max.y - 10.0f - graphHeight, safeArea.m_max.x - 10.0f,
		    safeArea.m_max.y - 10.0f);
		const Box2 plotRect = m_frameGraph.draw(m_prim, m_font, graphRect);
		m_sampleSpacing     = double(plotRect.width()) / double(m_frameGraph.sampleCount() - 1);

		m_prim->end2D();

		Gfx_EndPass(ctx);

		++m_frameCounter;
	}

private:
	void recordPresentStart(u64 frameStartNs)
	{
		const u64 lastPresentId = Gfx_GetLastPresentId();
		if (lastPresentId != 0 && lastPresentId != m_lastRecordedPresentId && m_previousFrameStartNs != 0)
		{
			m_presentStarts[lastPresentId % PresentStartCount] = {lastPresentId, m_previousFrameStartNs};
			m_lastRecordedPresentId                            = lastPresentId;
		}

		m_previousFrameStartNs = frameStartNs;
	}

	void updateDisplayTiming()
	{
		const u64 refreshNs = Gfx_GetDisplayTiming().refreshNs;
		if (refreshNs == 0 || refreshNs == m_refreshNs)
		{
			return;
		}

		m_refreshNs = refreshNs;

		char name[32];
		snprintf(name, sizeof(name), "%.0f Hz", 1e9 / double(refreshNs));
		m_frameGraph.setReferenceLine(m_refreshLine, nsToMs(refreshNs), name);
	}

	void readPresentTimings()
	{
		GfxPresentTiming reports[64];
		u32              count = 0;
		while ((count = Gfx_GetPresentTimings(ArrayView<GfxPresentTiming>(reports))) != 0)
		{
			for (u32 i = 0; i < count; ++i)
			{
				addPresentTiming(reports[i]);
			}
		}
	}

	void addPresentTiming(const GfxPresentTiming& report)
	{
		if (report.presentedNs == 0)
		{
			m_lastPresentedId = 0;
			return;
		}

		if (m_lastPresentedId != 0 && report.presentId == m_lastPresentedId + 1 && report.presentedNs > m_lastPresentedNs)
		{
			const u64 intervalNs = report.presentedNs - m_lastPresentedNs;
			m_frameGraph.addSample(m_displayIntervalSeries, nsToMs(intervalNs));

			if (m_refreshNs != 0 && m_presentInterval != 0)
			{
				const u64 refreshes = (intervalNs + m_refreshNs / 2) / m_refreshNs;
				if (refreshes > m_presentInterval)
				{
					m_missedRefreshes += refreshes - m_presentInterval;
				}
			}
		}

		m_lastPresentedId = report.presentId;
		m_lastPresentedNs = report.presentedNs;

		const PresentStart& start = m_presentStarts[report.presentId % PresentStartCount];
		if (start.presentId == report.presentId && report.presentedNs > start.frameStartNs)
		{
			m_frameGraph.addSample(m_presentLatencySeries, nsToMs(report.presentedNs - start.frameStartNs));
		}
	}

	void readGpuTimings()
	{
		GfxFrameTimes frameTimes;
		while (Gfx_GetFrameTimes(frameTimes))
		{
			m_thermalState = frameTimes.thermalState;

			if (!!(frameTimes.status & GfxTimingStatus::Unsupported))
			{
				continue;
			}

			const GfxQueueTime& graphics = frameTimes.graphics;
			if (graphics.endNs > graphics.beginNs)
			{
				m_frameGraph.addSample(m_gpuTimeSeries, nsToMs(graphics.endNs - graphics.beginNs));
			}

			m_frameGraph.addSample(m_gpuBusySeries, nsToMs(graphics.busyNs));
		}
	}

	void drawStatusText(Vec2 pos)
	{
		char refresh[64];
		if (m_refreshNs != 0)
		{
			snprintf(refresh, sizeof(refresh), "%.2f Hz (%.3f ms)", 1e9 / double(m_refreshNs), nsToMs(m_refreshNs));
		}
		else
		{
			snprintf(refresh, sizeof(refresh), "unknown");
		}

		char vsync[32];
		if (m_presentInterval != 0)
		{
			snprintf(vsync, sizeof(vsync), "interval %u", m_presentInterval);
		}
		else
		{
			snprintf(vsync, sizeof(vsync), "off");
		}

		char thermal[32];
		if (m_thermalState >= 0.0f)
		{
			snprintf(thermal, sizeof(thermal), "%.2f", m_thermalState);
		}
		else
		{
			snprintf(thermal, sizeof(thermal), "unknown");
		}

		char str[512];
		snprintf(str, sizeof(str),
		    "Refresh: %s\n"
		    "Vsync: %s\n"
		    "Present timing: %s\n"
		    "Missed refreshes: %llu\n"
		    "Thermal state: %s",
		    refresh, vsync, presentStageName(Gfx_GetCapability().presentTimingStage), m_missedRefreshes, thermal);
		m_font->draw(m_prim, pos, str);
	}

	struct PresentStart
	{
		u64 presentId    = 0;
		u64 frameStartNs = 0;
	};

	static constexpr float DefaultRefreshMs  = 1000.0f / 60.0f;
	static constexpr u32   PresentStartCount = 64;

	u32       m_frameCounter     = 0;
	u64       m_lastFrameStartNs = 0;
	LineGraph m_frameGraph{LineGraphDesc{
	    .scale    = LineGraphScale::Log,
	    .minScale = 2.0f * DefaultRefreshMs,
	    .xLabel   = "Frames ago",
	    .yLabel   = "Time",
	    .unit     = "ms"}};

	u32 m_frameSeries           = 0;
	u32 m_displayIntervalSeries = 0;
	u32 m_presentLatencySeries  = 0;
	u32 m_displayWaitSeries     = 0;
	u32 m_gpuTimeSeries         = 0;
	u32 m_gpuBusySeries         = 0;
	u32 m_refreshLine           = 0;

	PresentStart       m_presentStarts[PresentStartCount];
	u64                m_previousFrameStartNs  = 0;
	u64                m_lastRecordedPresentId = 0;
	u64                m_lastPresentedId       = 0;
	u64                m_lastPresentedNs       = 0;
	u64                m_refreshNs             = 0;
	unsigned long long m_missedRefreshes       = 0;
	float              m_thermalState          = -1.0f;
	double             m_scrollX               = 0.0;
	double             m_sampleSpacing         = 0.0;
};

int main(int argc, char** argv)
{
	AppConfig cfg;

	cfg.name      = "VSync (" RUSH_RENDER_API_NAME ")";
	cfg.width     = 640;
	cfg.height    = 480;
	cfg.resizable = true;
	cfg.argc      = argc;
	cfg.argv      = argv;

#ifdef RUSH_DEBUG
	cfg.debug = true;
#endif

	return Example_Main<VSyncApp>(cfg, argc, argv);
}
