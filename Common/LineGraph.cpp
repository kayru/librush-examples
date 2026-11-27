#include "LineGraph.h"

#include <Rush/GfxBitmapFont.h>
#include <Rush/GfxPrimitiveBatch.h>

#include <float.h>
#include <math.h>
#include <stdio.h>

namespace Rush
{

namespace
{

struct SeriesStats
{
	u32   count = 0;
	float last = 0.0f;
	float min  = 0.0f;
	float avg  = 0.0f;
	float max  = 0.0f;
};

const float      TextPadding            = 4.0f;
const float      ColumnGap              = 12.0f;
const float      TickLength             = 4.0f;
const float      MinTickSpacing         = 20.0f;
const ColorRGBA8 TextColor              = ColorRGBA8(220, 220, 220);
const ColorRGBA8 HeaderColor            = ColorRGBA8(140, 140, 140);
const ColorRGBA8 AxisColor              = ColorRGBA8(160, 160, 160);
const ColorRGBA8 GridColor              = ColorRGBA8(60, 60, 60);
const ColorRGBA8 LegendColor            = ColorRGBA8(0, 0, 0, 160);
const u32        StatColumns            = 4;
const char*      StatNames[StatColumns] = {"last", "min", "avg", "max"};

float niceStep(float range, float maxTicks)
{
	const float raw        = range / max(maxTicks, 1.0f);
	const float magnitude  = powf(10.0f, floorf(log10f(raw)));
	const float normalized = raw / magnitude;

	float nice = 10.0f;
	if (normalized <= 1.0f)
	{
		nice = 1.0f;
	}
	else if (normalized <= 2.0f)
	{
		nice = 2.0f;
	}
	else if (normalized <= 5.0f)
	{
		nice = 5.0f;
	}

	return nice * magnitude;
}

struct AxisTick
{
	float value;
	bool  labeled;
	int   decimals;
};

float niceValueAtLeast(float value)
{
	const float magnitude = powf(10.0f, floorf(log10f(value)));
	for (const float mantissa : {1.0f, 2.0f, 5.0f})
	{
		if (mantissa * magnitude >= value * (1.0f - 1e-4f))
		{
			return mantissa * magnitude;
		}
	}
	return 10.0f * magnitude;
}

void drawText(BitmapFontRenderer* font, PrimitiveBatch* prim, Vec2 pos, const char* str, ColorRGBA8 color)
{
	font->draw(prim, Vec2(floorf(pos.x + 0.5f), floorf(pos.y + 0.5f)), str, color);
}

int stepDecimals(float step)
{
	return step >= 1.0f ? 0 : int(ceilf(-log10f(step) - 1e-4f));
}

} // namespace

LineGraph::LineGraph(const LineGraphDesc& desc) : m_desc(desc)
{
	RUSH_ASSERT(desc.sampleCount >= 2);
	RUSH_ASSERT(desc.minScale > 0.0f);
}

u32 LineGraph::addSeries(const char* name, ColorRGBA8 color)
{
	Series series;
	series.name  = name;
	series.color = color;
	series.samples.resize(m_desc.sampleCount, NAN);
	m_series.push_back(std::move(series));
	return u32(m_series.size() - 1);
}

void LineGraph::beginSample(u64 sampleIndex)
{
	if (m_hasSamples && sampleIndex <= m_newestSample)
	{
		return;
	}

	const u64 oldestKept = sampleIndex - min<u64>(sampleIndex, m_desc.sampleCount - 1);
	const u64 first      = m_hasSamples ? max(m_newestSample + 1, oldestKept) : oldestKept;
	for (u64 index = first; index <= sampleIndex; ++index)
	{
		for (Series& series : m_series)
		{
			series.samples[index % m_desc.sampleCount] = NAN;
		}
	}

	m_newestSample = sampleIndex;
	m_hasSamples   = true;
}

void LineGraph::setSample(u32 series, u64 sampleIndex, float value)
{
	if (!m_hasSamples || sampleIndex > m_newestSample || m_newestSample - sampleIndex >= m_desc.sampleCount)
	{
		return;
	}

	m_series[series].samples[sampleIndex % m_desc.sampleCount] = value;
}

u32 LineGraph::addReferenceLine(float value, ColorRGBA8 color, const char* name)
{
	m_referenceLines.push_back({value, color, String(name)});
	return u32(m_referenceLines.size() - 1);
}

void LineGraph::setReferenceLine(u32 line, float value, const char* name)
{
	m_referenceLines[line].value = value;
	m_referenceLines[line].name  = name;
}

Box2 LineGraph::draw(PrimitiveBatch* prim, BitmapFontRenderer* font, const Box2& rect) const
{
	const u32 sampleCount = m_desc.sampleCount;

	auto sampleSlot = [&](u32 column) { return u32((m_newestSample + 1 + column) % sampleCount); };

	DynamicArray<SeriesStats> stats;
	stats.resize(m_series.size());

	float maxValue = m_desc.minScale;
	for (size_t seriesIndex = 0; seriesIndex < m_series.size(); ++seriesIndex)
	{
		const Series& series = m_series[seriesIndex];
		SeriesStats&  s      = stats[seriesIndex];
		s.min                = FLT_MAX;
		s.max                = -FLT_MAX;

		double sum = 0.0;
		for (u32 column = 0; column < sampleCount; ++column)
		{
			const float value = series.samples[sampleSlot(column)];
			if (isnan(value))
			{
				continue;
			}

			s.min  = min(s.min, value);
			s.max  = max(s.max, value);
			s.last = value;
			sum += value;
			++s.count;
		}

		if (s.count == 0)
		{
			s = {};
			continue;
		}

		s.avg    = float(sum / s.count);
		maxValue = max(maxValue, s.max);
	}

	prim->drawRect(rect, m_desc.backgroundColor);

	Vec2 prevFontScale = Vec2(1.0f);
	if (font)
	{
		prevFontScale = font->GetScale();
		font->setScale(1.0f);
	}

	const float lineHeight = font ? font->measure("0").y : 0.0f;

	Box2 plotRect = rect;
	if (font)
	{
		plotRect.m_min.y += TextPadding + lineHeight + TextPadding + lineHeight * 0.5f;
		plotRect.m_max.y -= TextPadding + lineHeight + TextPadding + lineHeight + TickLength;
	}

	const bool  logScale = m_desc.scale == LineGraphScale::Log;
	const float scaleMin = logScale ? m_desc.logMin : 0.0f;

	float                  scaleMax = 0.0f;
	DynamicArray<AxisTick> yTicks;
	if (logScale)
	{
		scaleMax = niceValueAtLeast(max(maxValue, scaleMin * 2.0f));

		const float decadeHeight = plotRect.height() / log10f(scaleMax / scaleMin);
		const float labelSpacing = max(MinTickSpacing, lineHeight * 1.5f);

		static const u32 Mantissas125[] = {1, 2, 5};
		static const u32 Mantissas13[]  = {1, 3};
		static const u32 Mantissas1[]   = {1};

		ArrayView<const u32> labeledMantissas = Mantissas1;
		if (decadeHeight * log10f(2.0f) >= labelSpacing)
		{
			labeledMantissas = Mantissas125;
		}
		else if (decadeHeight * log10f(3.0f) >= labelSpacing)
		{
			labeledMantissas = Mantissas13;
		}

		const int firstDecade = int(floorf(log10f(scaleMin) + 1e-4f));
		const int lastDecade  = int(floorf(log10f(scaleMax) + 1e-4f));
		for (int decade = firstDecade; decade <= lastDecade; ++decade)
		{
			for (u32 mantissa = 1; mantissa <= 9; ++mantissa)
			{
				const float value = float(mantissa) * powf(10.0f, float(decade));
				if (value < scaleMin * (1.0f - 1e-4f) || value > scaleMax * (1.0f + 1e-4f))
				{
					continue;
				}

				bool labeled = false;
				for (const u32 m : labeledMantissas)
				{
					labeled = labeled || m == mantissa;
				}

				yTicks.push_back({value, labeled, max(0, -decade)});
			}
		}
	}
	else
	{
		const float yTickSpacing = max(MinTickSpacing, lineHeight * 2.0f);
		const float yStep        = niceStep(maxValue, plotRect.height() / yTickSpacing);
		const u32   yTickCount   = u32(ceilf(maxValue / yStep - 1e-4f));
		const int   yDecimals    = stepDecimals(yStep);

		scaleMax = float(yTickCount) * yStep;
		for (u32 tick = 0; tick <= yTickCount; ++tick)
		{
			yTicks.push_back({float(tick) * yStep, true, yDecimals});
		}
	}

	char str[128];

	float nameWidth = 0.0f;
	float statWidth = 0.0f;
	if (font)
	{
		for (size_t seriesIndex = 0; seriesIndex < m_series.size(); ++seriesIndex)
		{
			nameWidth = max(nameWidth, font->measure(m_series[seriesIndex].name.c_str()).x);

			const SeriesStats& s = stats[seriesIndex];
			for (const float value : {s.last, s.min, s.avg, s.max})
			{
				snprintf(str, sizeof(str), m_desc.valueFormat, value);
				statWidth = max(statWidth, font->measure(str).x);
			}
		}

		for (const char* name : StatNames)
		{
			statWidth = max(statWidth, font->measure(name).x);
		}

		float yLabelWidth = 0.0f;
		for (const AxisTick& tick : yTicks)
		{
			if (tick.labeled)
			{
				snprintf(str, sizeof(str), "%.*f", tick.decimals, tick.value);
				yLabelWidth = max(yLabelWidth, font->measure(str).x);
			}
		}

		plotRect.m_min.x += TextPadding + yLabelWidth + TextPadding + TickLength;
	}

	auto toX = [&](float index) { return plotRect.m_min.x + plotRect.width() * index / float(sampleCount - 1); };
	auto toY = [&](float value)
	{
		float t = 0.0f;
		if (logScale)
		{
			t = log10f(max(value, scaleMin) / scaleMin) / log10f(scaleMax / scaleMin);
		}
		else
		{
			t = (value - scaleMin) / (scaleMax - scaleMin);
		}
		return plotRect.m_max.y - plotRect.height() * t;
	};

	for (const AxisTick& tick : yTicks)
	{
		const float y = toY(tick.value);
		if (tick.labeled && tick.value > scaleMin)
		{
			prim->drawLine(Vec2(plotRect.m_min.x, y), Vec2(plotRect.m_max.x, y), GridColor);
		}

		const float tickLength = tick.labeled ? TickLength : TickLength * 0.5f;
		prim->drawLine(Vec2(plotRect.m_min.x - tickLength, y), Vec2(plotRect.m_min.x, y), AxisColor);

		if (font && tick.labeled)
		{
			snprintf(str, sizeof(str), "%.*f", tick.decimals, tick.value);
			const float width = font->measure(str).x;
			drawText(font, prim, Vec2(plotRect.m_min.x - TickLength - TextPadding - width, y - lineHeight * 0.5f), str,
			    TextColor);
		}
	}

	const float xLabelWidth  = font ? font->measure("0000").x : 0.0f;
	const float xTickSpacing = max(MinTickSpacing, xLabelWidth * 2.0f);
	const u32   xStep        = max(1u, u32(niceStep(float(sampleCount - 1), plotRect.width() / xTickSpacing)));
	for (u32 samplesAgo = 0; samplesAgo < sampleCount; samplesAgo += xStep)
	{
		const float x = toX(float(sampleCount - 1 - samplesAgo));
		prim->drawLine(Vec2(x, plotRect.m_max.y), Vec2(x, plotRect.m_max.y + TickLength), AxisColor);

		if (font)
		{
			snprintf(str, sizeof(str), "%u", samplesAgo);
			const float width = font->measure(str).x;
			drawText(font, prim, Vec2(x - width * 0.5f, plotRect.m_max.y + TickLength + TextPadding), str, TextColor);
		}
	}

	prim->drawLine(Vec2(plotRect.m_min.x, plotRect.m_min.y), Vec2(plotRect.m_min.x, plotRect.m_max.y), AxisColor);
	prim->drawLine(Vec2(plotRect.m_min.x, plotRect.m_max.y), Vec2(plotRect.m_max.x, plotRect.m_max.y), AxisColor);

	auto isVisible = [&](const ReferenceLine& line) { return line.value >= scaleMin && line.value <= scaleMax; };

	for (const ReferenceLine& line : m_referenceLines)
	{
		if (!isVisible(line))
		{
			continue;
		}

		const float y = toY(line.value);
		prim->drawLine(Vec2(plotRect.m_min.x, y), Vec2(plotRect.m_max.x, y), line.color);
	}

	for (const Series& series : m_series)
	{
		bool  hasPrevious    = false;
		u32   previousColumn = 0;
		float previousValue  = 0.0f;
		for (u32 column = 0; column < sampleCount; ++column)
		{
			const float value = series.samples[sampleSlot(column)];
			if (isnan(value))
			{
				continue;
			}

			const Vec2 point(toX(float(column)), toY(value));
			if (hasPrevious && column - previousColumn - 1 <= m_desc.maxGapSamples)
			{
				prim->drawLine(Vec2(toX(float(previousColumn)), toY(previousValue)), point, series.color);
			}
			else
			{
				prim->drawRect(Box2(point - Vec2(1.0f), point + Vec2(1.0f)), series.color);
			}

			hasPrevious    = true;
			previousColumn = column;
			previousValue  = value;
		}
	}

	if (!font)
	{
		return plotRect;
	}

	DynamicArray<float> labelTops;
	for (const ReferenceLine& line : m_referenceLines)
	{
		if (!isVisible(line))
		{
			continue;
		}

		const float y     = toY(line.value);
		const float textY = y - lineHeight - 1.0f >= plotRect.m_min.y ? y - lineHeight - 1.0f : y + 2.0f;

		bool overlaps = false;
		for (const float top : labelTops)
		{
			overlaps = overlaps || fabsf(top - textY) < lineHeight + 1.0f;
		}

		if (overlaps)
		{
			continue;
		}

		labelTops.push_back(textY);
		ColorRGBA8 color = line.color;
		color.a          = 255;
		drawText(font, prim, Vec2(plotRect.m_min.x + TextPadding, textY), line.name.c_str(), color);
	}

	if (m_desc.unit[0])
	{
		snprintf(str, sizeof(str), "%s (%s)", m_desc.yLabel, m_desc.unit);
	}
	else
	{
		snprintf(str, sizeof(str), "%s", m_desc.yLabel);
	}
	drawText(font, prim, rect.m_min + Vec2(TextPadding), str, HeaderColor);

	const float xTitleWidth = font->measure(m_desc.xLabel).x;
	const float xTitleY     = rect.m_max.y - TextPadding - lineHeight;
	drawText(font, prim, Vec2(plotRect.center().x - xTitleWidth * 0.5f, xTitleY), m_desc.xLabel, HeaderColor);

	const float legendWidth  = TextPadding + nameWidth + StatColumns * (ColumnGap + statWidth) + TextPadding;
	const float legendHeight = TextPadding + float(m_series.size() + 1) * (lineHeight + TextPadding);
	const Box2  legendRect(plotRect.m_min.x + TextPadding, plotRect.m_max.y - TextPadding - legendHeight,
	    plotRect.m_min.x + TextPadding + legendWidth, plotRect.m_max.y - TextPadding);

	prim->drawRect(legendRect, LegendColor);
	prim->drawLine(Vec2(legendRect.m_min.x, legendRect.m_min.y), Vec2(legendRect.m_max.x, legendRect.m_min.y), AxisColor);
	prim->drawLine(Vec2(legendRect.m_max.x, legendRect.m_min.y), Vec2(legendRect.m_max.x, legendRect.m_max.y), AxisColor);
	prim->drawLine(Vec2(legendRect.m_max.x, legendRect.m_max.y), Vec2(legendRect.m_min.x, legendRect.m_max.y), AxisColor);
	prim->drawLine(Vec2(legendRect.m_min.x, legendRect.m_max.y), Vec2(legendRect.m_min.x, legendRect.m_min.y), AxisColor);

	const float nameX = legendRect.m_min.x + TextPadding;
	auto        statX = [&](u32 column) { return nameX + nameWidth + ColumnGap + column * (statWidth + ColumnGap); };

	float rowY = legendRect.m_min.y + TextPadding;
	for (u32 column = 0; column < StatColumns; ++column)
	{
		const float width = font->measure(StatNames[column]).x;
		drawText(font, prim, Vec2(statX(column) + statWidth - width, rowY), StatNames[column], HeaderColor);
	}

	for (size_t seriesIndex = 0; seriesIndex < m_series.size(); ++seriesIndex)
	{
		rowY += lineHeight + TextPadding;

		const Series& series = m_series[seriesIndex];
		drawText(font, prim, Vec2(nameX, rowY), series.name.c_str(), series.color);

		const SeriesStats& s                   = stats[seriesIndex];
		const float        values[StatColumns] = {s.last, s.min, s.avg, s.max};
		for (u32 column = 0; column < StatColumns; ++column)
		{
			if (s.count == 0)
			{
				snprintf(str, sizeof(str), "-");
			}
			else
			{
				snprintf(str, sizeof(str), m_desc.valueFormat, values[column]);
			}

			const float width = font->measure(str).x;
			drawText(font, prim, Vec2(statX(column) + statWidth - width, rowY), str, series.color);
		}
	}

	font->setScale(prevFontScale);

	return plotRect;
}

} // namespace Rush
