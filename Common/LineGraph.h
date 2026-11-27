#pragma once

#include <Rush/MathTypes.h>
#include <Rush/UtilArray.h>
#include <Rush/UtilColor.h>
#include <Rush/UtilString.h>

namespace Rush
{

class PrimitiveBatch;
class BitmapFontRenderer;

enum class LineGraphScale : u8
{
	Linear,
	Log,
};

struct LineGraphDesc
{
	u32            sampleCount     = 256;
	u32            maxGapSamples   = 4;
	LineGraphScale scale           = LineGraphScale::Linear;
	float          minScale        = 1.0f;
	float          logMin          = 0.1f;
	const char*    valueFormat     = "%.1f";
	const char*    xLabel          = "Samples ago";
	const char*    yLabel          = "Value";
	const char*    unit            = "";
	ColorRGBA8     backgroundColor = ColorRGBA8(0, 0, 0, 160);
};

class LineGraph
{
public:
	explicit LineGraph(const LineGraphDesc& desc = LineGraphDesc());

	u32  addSeries(const char* name, ColorRGBA8 color);
	void beginSample(u64 sampleIndex);
	void setSample(u32 series, u64 sampleIndex, float value);
	u32  addReferenceLine(float value, ColorRGBA8 color, const char* name);
	void setReferenceLine(u32 line, float value, const char* name);

	Box2 draw(PrimitiveBatch* prim, BitmapFontRenderer* font, const Box2& rect) const;

	u32 sampleCount() const { return m_desc.sampleCount; }

private:
	struct Series
	{
		String              name;
		ColorRGBA8          color;
		DynamicArray<float> samples;
	};

	struct ReferenceLine
	{
		float      value;
		ColorRGBA8 color;
		String     name;
	};

	LineGraphDesc               m_desc;
	DynamicArray<Series>        m_series;
	DynamicArray<ReferenceLine> m_referenceLines;
	u64                         m_newestSample = 0;
	bool                        m_hasSamples   = false;
};

} // namespace Rush
