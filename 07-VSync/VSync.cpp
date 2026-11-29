#include <Rush/GfxBitmapFont.h>
#include <Rush/GfxDevice.h>
#include <Rush/GfxPrimitiveBatch.h>
#include <Rush/Platform.h>
#include <Rush/UtilLog.h>
#include <Rush/UtilTimer.h>
#include <Rush/Window.h>

#include <Common/ExampleApp.h>
#include <Common/FramePacer.h>
#include <Common/CommandLine.h>
#include <Common/LineGraph.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <utility>

namespace
{

bool g_noPacing   = false;
u32  g_targetRate = 0;
int  g_presentMode = -1;

const ColorRGBA8 KeyColor   = ColorRGBA8(255, 210, 90);
const ColorRGBA8 LabelColor = ColorRGBA8(190, 190, 190);
const ColorRGBA8 ValueColor = ColorRGBA8(255, 255, 255);
const ColorRGBA8 UnitColor  = ColorRGBA8(115, 115, 115);

bool isDigit(char c)
{
	return c >= '0' && c <= '9';
}

bool isNumberChar(const char* str, size_t i)
{
	if (isDigit(str[i]))
	{
		return true;
	}

	return str[i] == '.' && i > 0 && isDigit(str[i - 1]) && isDigit(str[i + 1]);
}

Vec2 drawValue(BitmapFontRenderer* font, PrimitiveBatch* prim, Vec2 pos, const char* value)
{
	const size_t length = strlen(value);

	bool hasNumber = false;
	for (size_t i = 0; i < length; ++i)
	{
		hasNumber = hasNumber || isDigit(value[i]);
	}

	if (!hasNumber)
	{
		return font->draw(prim, pos, value, ValueColor);
	}

	char   segment[64];
	size_t start = 0;
	while (start < length)
	{
		const bool number = isNumberChar(value, start);
		size_t     end    = start;
		while (end < length && isNumberChar(value, end) == number)
		{
			++end;
		}

		const size_t segmentLength = min(end - start, sizeof(segment) - 1);
		memcpy(segment, value + start, segmentLength);
		segment[segmentLength] = 0;

		pos.x = font->draw(prim, pos, segment, number ? ValueColor : UnitColor).x;
		start = end;
	}

	return pos;
}

const u32 TargetRateStep = 15;
const u32 MaxTargetRate  = 240;

u32 fasterRate(u32 rate)
{
	if (rate == 0)
	{
		return 0;
	}

	const u32 next = (rate / TargetRateStep + 1) * TargetRateStep;
	return next <= MaxTargetRate ? next : 0;
}

u32 slowerRate(u32 rate)
{
	if (rate == 0 || rate > MaxTargetRate)
	{
		return MaxTargetRate;
	}

	return max(TargetRateStep, (rate - 1) / TargetRateStep * TargetRateStep);
}

const char* presentModeName(GfxPresentMode mode)
{
	switch (mode)
	{
	case GfxPresentMode::FifoRelaxed: return "FIFO relaxed";
	case GfxPresentMode::Mailbox: return "mailbox";
	case GfxPresentMode::Immediate: return "immediate";
	default: return "FIFO";
	}
}

enum class StepDirection
{
	Previous,
	Next,
};

GfxPresentMode stepPresentMode(GfxPresentMode mode, StepDirection direction)
{
	const GfxCapability& caps  = Gfx_GetCapability();
	const u32            count = u32(GfxPresentMode::count);
	for (u32 step = 1; step <= count; ++step)
	{
		const u32            offset    = direction == StepDirection::Next ? step : count - step;
		const GfxPresentMode candidate = GfxPresentMode((u32(mode) + offset) % count);
		if (caps.supportsPresentMode(candidate))
		{
			return candidate;
		}
	}
	return mode;
}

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

double wrapPositive(double value, double period)
{
	return value - floor(value / period) * period;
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
		m_vsyncOnInterval  = max(1u, m_presentInterval);
		if (g_presentMode >= 0)
		{
			const GfxPresentMode mode = GfxPresentMode(g_presentMode);
			Gfx_SetPresentMode(mode);
			m_presentInterval = Gfx_IsPresentModeSynced(mode) ? m_vsyncOnInterval : 0;
		}
		m_events.setOwner(m_window);
		m_barX = m_window->getSizeFloat().x;

		m_frameSeries           = m_frameGraph.addSeries("CPU frame", ColorRGBA8(255, 192, 64));
		m_displayedTimeSeries   = m_frameGraph.addSeries("Displayed time", ColorRGBA8(64, 224, 224));
		m_inputLatencySeries    = m_frameGraph.addSeries("Input latency", ColorRGBA8(192, 128, 255));
		m_displayWaitSeries     = m_frameGraph.addSeries("Display wait", ColorRGBA8(255, 96, 160));
		m_gpuTimeSeries         = m_frameGraph.addSeries("GPU time", ColorRGBA8(200, 220, 80));
		m_gpuBusySeries         = m_frameGraph.addSeries("GPU busy", ColorRGBA8(64, 160, 255));

		for (u64 refreshes = 1; refreshes <= MaxTargetRefreshes; ++refreshes)
		{
			const ColorRGBA8 color = refreshes == 1 ? ColorRGBA8(64, 192, 64) : ColorRGBA8(64, 192, 64, 72);
			m_refreshLines[refreshes - 1] = m_frameGraph.addReferenceLine(0.0f, color, "");
		}
		setRefreshLines(u64(DefaultRefreshMs * 1e6));
	}

	void resume() override { m_resumed = true; }

	void onUpdate() override
	{
		const u64 frameStartNs = Timer::nowNs();
		const u64  deltaNs     = frameStartNs - m_lastFrameStartNs;
		const bool resumed     = std::exchange(m_resumed, false);
		m_lastFrameStartNs     = frameStartNs;

		const u64 frameIndex = Gfx_GetFrameIndex();
		m_frameGraph.beginSample(frameIndex);

		const u64 displayWaitNs = Gfx_Stats().displayWaitNs;
		Gfx_ResetStats();

		handleEvents();

		recordPresentStart(frameStartNs, frameIndex);
		updateDisplayTiming();
		readPresentTimings();
		readGpuTimings();

		if (frameIndex != 0 && !resumed)
		{
			m_frameGraph.setSample(m_frameSeries, frameIndex - 1, nsToMs(deltaNs));
			m_frameGraph.setSample(m_displayWaitSeries, frameIndex - 1, nsToMs(displayWaitNs));
		}

		const double expectedFrameMs = expectedRefreshes() * (m_refreshNs ? double(m_refreshNs) * 1e-6 : DefaultRefreshMs);
		const double deltaMs         = double(deltaNs) * 1e-6;
		if (m_presentInterval != 0 && !resumed && deltaMs > expectedFrameMs * 1.5)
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
		const double scrollX    = (m_dragging ? 0.0 : m_sampleSpacing) - double(m_dragDelta.x);
		const double scrollY    = -double(m_dragDelta.y);
		m_dragDelta             = Vec2(0.0f);
		m_scrollX += scrollX;
		m_scrollY += scrollY;

		const float checkerSize    = 64.0f;
		const float checkerOffsetX = float(wrapPositive(m_scrollX, 2.0 * checkerSize));
		const float checkerOffsetY = float(wrapPositive(m_scrollY, 2.0 * checkerSize));
		const u32   checkerColumns = u32(windowSize.x / checkerSize) + 3;
		const u32   checkerRows    = u32(windowSize.y / checkerSize) + 3;
		for (u32 row = 0; row < checkerRows; ++row)
		{
			for (u32 column = row & 1; column < checkerColumns; column += 2)
			{
				const float x = float(column) * checkerSize - checkerOffsetX;
				const float y = float(row) * checkerSize - checkerOffsetY;
				m_prim->drawRect(Box2(x, y, x + checkerSize, y + checkerSize), ColorRGBA8(18, 30, 42));
			}
		}

		if (windowSize.x > 0.0f)
		{
			const double width = windowSize.x;
			m_barX             = min(m_barX, width) - scrollX;
			m_barX             = width - wrapPositive(width - m_barX, width);
		}

		const float posX = float(m_barX);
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

		drawCursorBox(m_window->getMouseState().pos);

		m_prim->end2D();

		Gfx_EndPass(ctx);

		++m_frameCounter;

		scheduleNextFrame();
	}

private:
	void handleEvents()
	{
		for (const WindowEvent& e : m_events)
		{
			switch (e.type)
			{
			case WindowEventType_MouseDown:
				if (e.button == 0)
				{
					m_dragging = true;
					m_dragPos  = e.pos;
				}
				break;
			case WindowEventType_MouseMove:
				if (m_dragging)
				{
					m_dragDelta += e.pos - m_dragPos;
					m_dragPos = e.pos;
				}
				break;
			case WindowEventType_MouseUp:
				if (e.button == 0 && m_dragging)
				{
					m_dragDelta += e.pos - m_dragPos;
					m_dragging = false;
				}
				break;
			case WindowEventType_KeyDown: handleKey(e.code); break;
			default: break;
			}
		}

		m_events.clear();
	}

	void handleKey(Key code)
	{
		switch (code)
		{
		case Key_V:
			if (m_presentInterval != 0 && m_targetIntervalNs == 0)
			{
				m_targetIntervalNs = m_refreshNs;
			}

			m_presentInterval = m_presentInterval != 0 ? 0 : m_vsyncOnInterval;
			Gfx_SetPresentInterval(m_presentInterval);
			snapTargetToRefresh();
			m_pacer.reset();
			break;
		case Key_Left:
		case Key_Right:
		{
			const StepDirection  direction = code == Key_Right ? StepDirection::Next : StepDirection::Previous;
			const GfxPresentMode mode      = stepPresentMode(Gfx_GetPresentMode(), direction);
			if (m_presentInterval != 0 && !Gfx_IsPresentModeSynced(mode) && m_targetIntervalNs == 0)
			{
				m_targetIntervalNs = m_refreshNs;
			}

			Gfx_SetPresentMode(mode);
			m_presentInterval = Gfx_IsPresentModeSynced(mode) ? m_vsyncOnInterval : 0;
			snapTargetToRefresh();
			m_pacer.reset();
			break;
		}
		case Key_P:
			m_pacing = !m_pacing;
			m_pacer.reset();
			break;
		case Key_Up: stepTargetRate(true); break;
		case Key_Down: stepTargetRate(false); break;
		default: break;
		}
	}

	u64 targetIntervalNs() const
	{
		return m_targetIntervalNs;
	}

	void snapTargetToRefresh()
	{
		if (m_presentInterval == 0 || m_refreshNs == 0 || m_targetIntervalNs == 0)
		{
			return;
		}

		const double refreshes = double(m_targetIntervalNs) / double(m_refreshNs);
		const u64    nearest   = clamp<u64>(u64(refreshes + 0.5), 1, MaxTargetRefreshes);
		m_targetIntervalNs     = nearest * m_refreshNs;
	}

	void stepTargetRate(bool faster)
	{
		if (m_presentInterval != 0 && m_refreshNs != 0)
		{
			const u64 refreshes = m_targetIntervalNs != 0 ? m_pacer.refreshesPerFrame(m_targetIntervalNs) : 1;
			const u64 next      = faster ? max<u64>(1, refreshes - 1) : min<u64>(MaxTargetRefreshes, refreshes + 1);
			m_targetIntervalNs  = next * m_refreshNs;
			return;
		}

		const u32 rate     = m_targetIntervalNs != 0 ? u32(1e9 / double(m_targetIntervalNs) + 0.5) : 0;
		const u32 nextRate = faster ? fasterRate(rate) : slowerRate(rate);
		m_targetIntervalNs = nextRate != 0 ? 1'000'000'000ull / nextRate : 0;
	}

	u64 expectedRefreshes() const
	{
		const u64 intervalNs = targetIntervalNs();
		return intervalNs != 0 ? m_pacer.refreshesPerFrame(intervalNs) : m_presentInterval;
	}

	void scheduleNextFrame()
	{
		const u64 intervalNs = targetIntervalNs();
		if (!m_pacing && intervalNs == 0)
		{
			return;
		}

		const bool alignToDisplay = m_pacing && m_presentInterval != 0;
		const u64  startNs =
		    m_pacer.scheduleNextFrame(Timer::nowNs(), Gfx_GetLastPresentId() + 1, intervalNs, alignToDisplay);
		if (startNs != 0)
		{
			Platform_SetNextFrameStart(startNs);
		}
	}

	void recordPresentStart(u64 frameStartNs, u64 frameIndex)
	{
		const u64 lastPresentId = Gfx_GetLastPresentId();
		if (lastPresentId != 0 && lastPresentId != m_lastRecordedPresentId && m_previousFrameStartNs != 0)
		{
			m_presentStarts[lastPresentId % PresentStartCount] = {lastPresentId, m_previousFrameStartNs, frameIndex - 1};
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
		m_pacer.setRefresh(refreshNs);

		setRefreshLines(refreshNs);
	}

	void setRefreshLines(u64 refreshNs)
	{
		for (u64 refreshes = 1; refreshes <= MaxTargetRefreshes; ++refreshes)
		{
			const u64 intervalNs = refreshes * refreshNs;
			char      name[32];
			snprintf(name, sizeof(name), "%.3g ms (%.0f Hz)", nsToMs(intervalNs), 1e9 / double(intervalNs));
			m_frameGraph.setReferenceLine(m_refreshLines[refreshes - 1], nsToMs(intervalNs), name);
		}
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
			return;
		}

		m_pacer.addPresentTiming(report.presentId, report.presentedNs);

		const PresentStart& start      = m_presentStarts[report.presentId % PresentStartCount];
		const bool          knownStart = start.presentId == report.presentId;

		if (m_lastPresentedId != 0 && report.presentId > m_lastPresentedId && report.presentedNs > m_lastPresentedNs)
		{
			const u64 intervalNs = report.presentedNs - m_lastPresentedNs;
			if (m_lastPresentedFrameKnown)
			{
				m_frameGraph.setSample(m_displayedTimeSeries, m_lastPresentedFrameIndex, nsToMs(intervalNs));
			}

			if (m_refreshNs != 0 && m_presentInterval != 0)
			{
				const u64 expected  = expectedRefreshes();
				const u64 refreshes = (intervalNs + m_refreshNs / 2) / m_refreshNs;
				if (refreshes > expected)
				{
					++m_missedPresents;
				}
			}
		}

		m_lastPresentedId         = report.presentId;
		m_lastPresentedNs         = report.presentedNs;
		m_lastPresentedFrameIndex = start.frameIndex;
		m_lastPresentedFrameKnown = knownStart;

		if (knownStart && report.presentedNs > start.frameStartNs)
		{
			m_frameGraph.setSample(m_inputLatencySeries, start.frameIndex, nsToMs(report.presentedNs - start.frameStartNs));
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
				m_frameGraph.setSample(m_gpuTimeSeries, frameTimes.frame, nsToMs(graphics.endNs - graphics.beginNs));
			}

			m_frameGraph.setSample(m_gpuBusySeries, frameTimes.frame, nsToMs(graphics.busyNs));
		}
	}

	void drawCursorBox(Vec2 pos)
	{
		const ColorRGBA8 color(255, 255, 255, 96);
		const float      halfSize = 16.0f;
		const Vec2       center(floorf(pos.x) + 0.5f, floorf(pos.y) + 0.5f);
		const Vec2       a = center - Vec2(halfSize);
		const Vec2       b = center + Vec2(halfSize);

		m_prim->drawLine(Vec2(a.x, a.y), Vec2(b.x, a.y), color);
		m_prim->drawLine(Vec2(b.x, a.y), Vec2(b.x, b.y), color);
		m_prim->drawLine(Vec2(b.x, b.y), Vec2(a.x, b.y), color);
		m_prim->drawLine(Vec2(a.x, b.y), Vec2(a.x, a.y), color);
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

		char budget[32];
		snprintf(budget, sizeof(budget), "%.1f ms", nsToMs(m_pacer.budgetNs()));

		char target[32];
		if (m_targetIntervalNs == 0 && m_presentInterval != 0 && m_refreshNs != 0)
		{
			snprintf(target, sizeof(target), "%.1f fps", 1e9 / double(m_refreshNs));
		}
		else if (m_targetIntervalNs == 0)
		{
			snprintf(target, sizeof(target), "unlimited");
		}
		else
		{
			snprintf(target, sizeof(target), "%.1f fps", 1e9 / double(m_targetIntervalNs));
		}

		char display[32];
		if (m_presentInterval != 0 && m_refreshNs != 0)
		{
			const u64 intervalNs = m_targetIntervalNs != 0 ? m_pacer.refreshesPerFrame(m_targetIntervalNs) * m_refreshNs : m_refreshNs;
			snprintf(display, sizeof(display), "%.1f fps", 1e9 / double(intervalNs));
		}
		else
		{
			snprintf(display, sizeof(display), "unknown");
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

		const float lineHeight = m_font->measure("0").y;
		const float keyX       = pos.x + m_font->measure("Present mode: FIFO relaxed").x + 12.0f;

		char missed[32];
		snprintf(missed, sizeof(missed), "%llu", m_missedPresents);

		auto drawLine = [&](const char* key, const char* label, const char* value)
		{
			const Vec2 labelEnd = m_font->draw(m_prim, pos, label, LabelColor);
			drawValue(m_font, m_prim, Vec2(labelEnd.x, pos.y), value);

			if (key)
			{
				m_font->draw(m_prim, Vec2(keyX, pos.y), key, KeyColor);
			}

			pos.y += lineHeight;
		};

		drawLine("V", "Vsync: ", m_presentInterval != 0 ? "on" : "off");
		drawLine("Left/Right", "Present mode: ", presentModeName(Gfx_GetPresentMode()));
		drawLine("P", "Frame pacing: ", m_pacing ? "on" : "off");
		drawLine("Up/Down", "Target rate: ", target);
		drawLine("Left mouse drag", "Grid: ", m_dragging ? "dragging" : "scrolling");
		pos.y += lineHeight;

		if (m_pacing && m_presentInterval != 0)
		{
			drawLine(nullptr, "Pacing budget: ", budget);
		}

		drawLine(nullptr, "Display rate: ", display);
		drawLine(nullptr, "Refresh: ", refresh);
		drawLine(nullptr, "Present timing: ", presentStageName(Gfx_GetCapability().presentTimingStage));
		drawLine(nullptr, "Missed presents: ", missed);
		drawLine(nullptr, "Thermal state: ", thermal);
	}

	struct PresentStart
	{
		u64 presentId    = 0;
		u64 frameStartNs = 0;
		u64 frameIndex   = 0;
	};

	static constexpr float DefaultRefreshMs  = 1000.0f / 60.0f;
	static constexpr u32   PresentStartCount  = 64;
	static constexpr u64   MaxTargetRefreshes = 8;

	u32       m_frameCounter     = 0;
	u64       m_lastFrameStartNs = 0;
	bool      m_resumed          = false;
	LineGraph m_frameGraph{LineGraphDesc{
	    .scale    = LineGraphScale::Log,
	    .minScale = 2.0f * DefaultRefreshMs,
	    .xLabel   = "Frames ago",
	    .yLabel   = "Time",
	    .unit     = "ms"}};

	u32 m_frameSeries           = 0;
	u32 m_displayedTimeSeries   = 0;
	u32 m_inputLatencySeries    = 0;
	u32 m_displayWaitSeries     = 0;
	u32 m_gpuTimeSeries         = 0;
	u32 m_gpuBusySeries         = 0;
	u32 m_refreshLines[MaxTargetRefreshes] = {};

	PresentStart       m_presentStarts[PresentStartCount];
	u64                m_previousFrameStartNs  = 0;
	u64                m_lastRecordedPresentId = 0;
	u64                m_lastPresentedId       = 0;
	u64                m_lastPresentedNs       = 0;
	u64                m_lastPresentedFrameIndex = 0;
	bool               m_lastPresentedFrameKnown = false;
	u64                m_refreshNs             = 0;
	unsigned long long m_missedPresents        = 0;
	float              m_thermalState          = -1.0f;
	WindowEventListener m_events;
	FramePacer          m_pacer;
	bool                m_pacing          = !g_noPacing;
	u32                 m_vsyncOnInterval = 1;
	u64                 m_targetIntervalNs = g_targetRate != 0 ? 1'000'000'000ull / g_targetRate : 0;

	double             m_scrollX               = 0.0;
	double             m_scrollY               = 0.0;
	bool               m_dragging              = false;
	Vec2               m_dragPos               = Vec2(0.0f);
	Vec2               m_dragDelta             = Vec2(0.0f);
	double             m_sampleSpacing         = 0.0;
	double             m_barX                  = 0.0;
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

	CommandLine args;
	args.addSwitch("no-pacing", 0, &g_noPacing, "Start with frame pacing off");
	args.addU32("target-fps", 0, &g_targetRate, "N", "Target frame rate, 0 for unlimited");
	args.addChoice("present-mode", 0, &g_presentMode,
	    {{"fifo", int(GfxPresentMode::Fifo)}, {"fifo-relaxed", int(GfxPresentMode::FifoRelaxed)},
	        {"mailbox", int(GfxPresentMode::Mailbox)}, {"immediate", int(GfxPresentMode::Immediate)}},
	    "Present mode");

	return Example_Main<VSyncApp>(cfg, argc, argv, &args);
}
