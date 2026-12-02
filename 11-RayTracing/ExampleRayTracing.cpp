#include "ExampleRayTracing.h"

#include <Rush/GfxBitmapFont.h>
#include <Rush/GfxPrimitiveBatch.h>
#include <Rush/Platform.h>
#include <Rush/UtilLog.h>
#include <Rush/Window.h>

#include <Common/CommandLine.h>

#include <Rush/MathTypes.h>
#include <Rush/UtilFile.h>
#include <Rush/UtilHash.h>
#include <Rush/UtilLog.h>

#ifdef __GNUC__
#define sprintf_s sprintf // TODO: make a common cross-compiler/platform equivalent
#endif

static AppConfig g_appCfg;

enum class ShaderArg
{
	Bento,
	Native,
};

static int g_shader = int(ShaderArg::Bento);

int main(int argc, char** argv)
{
	g_appCfg.name = "RayTracing (" RUSH_RENDER_API_NAME ")";

	g_appCfg.width     = 1280;
	g_appCfg.height    = 720;
	g_appCfg.argc      = argc;
	g_appCfg.argv      = argv;
	g_appCfg.resizable = true;

#ifdef RUSH_DEBUG
	g_appCfg.debug = true;
	Log::breakOnError = true;
#endif

	CommandLine args;
	args.addChoice("shader", 0, &g_shader, {{"bento", int(ShaderArg::Bento)}, {"native", int(ShaderArg::Native)}},
	    "Ray query shader source");

	return Example_Main<ExampleRayTracing>(g_appCfg, argc, argv, &args);
}


ExampleRayTracing::ExampleRayTracing() : ExampleApp()
{
	m_constantBuffer = Gfx_CreateBuffer(GfxBufferFlags::TransientConstant);

	const GfxCapability& caps = Gfx_GetCapability();
	if (!caps.rayTracingInline)
	{
		m_startupError = "Ray queries are not supported.";
		return;
	}

	m_nativePipeline = createPipeline(false);
	m_bentoPipeline  = createPipeline(true);
	if (!m_nativePipeline.valid() && !m_bentoPipeline.valid())
	{
		m_startupError = "Failed to create RayQuery pipelines.";
		return;
	}

	m_bento = m_bentoPipeline.valid() && (g_shader == int(ShaderArg::Bento) || !m_nativePipeline.valid());
	m_windowEvents.setOwner(m_window);
}

GfxOwn<GfxComputePipeline> ExampleRayTracing::createPipeline(bool bento)
{
	GfxShaderSource shaderSource =
	    loadShaderFromFile(bento ? RUSH_SHADER_NAME("RayQuery.bento.main") : RUSH_SHADER_NAME("RayQuery.hlsl"));
	if (shaderSource.empty())
	{
		RUSH_LOG_ERROR("Failed to load %s RayQuery shader", bento ? "Bento" : "native");
		return {};
	}
	if (bento)
	{
		shaderSource.entry = "main";
	}

	GfxOwn<GfxComputeShader> computeShader = Gfx_CreateComputeShader(shaderSource);
	if (!computeShader.valid())
	{
		RUSH_LOG_ERROR("Failed to create %s RayQuery shader", bento ? "Bento" : "native");
		return {};
	}

	GfxComputePipelineDesc pipelineDesc;
	pipelineDesc.cs = computeShader.get();
	if (bento)
	{
		// Shokado puts buffers in set 0 and images and scenes in set 1.
		pipelineDesc.bindings.descriptorSets[0].constantBuffers        = 1;
		pipelineDesc.bindings.descriptorSets[1].rwImages               = 1;
		pipelineDesc.bindings.descriptorSets[1].accelerationStructures = 1;
		pipelineDesc.bindings.descriptorSets[1].stageFlags             = GfxStageFlags::Compute;
	}
	else
	{
		pipelineDesc.bindings.descriptorSets[0].constantBuffers        = 1;
		pipelineDesc.bindings.descriptorSets[0].rwImages               = 1;
		pipelineDesc.bindings.descriptorSets[0].accelerationStructures = 1;
	}
	pipelineDesc.workGroupSize = {8, 8, 1};

	return Gfx_CreateComputePipeline(pipelineDesc);
}

ExampleRayTracing::~ExampleRayTracing()
{
	m_windowEvents.setOwner(nullptr);
}

void ExampleRayTracing::onUpdate()
{
	if (!m_startupError.empty())
	{
		renderMessage(m_startupError.c_str());
		return;
	}

	for (const WindowEvent& e : m_windowEvents)
	{
		if (e.type == WindowEventType_KeyDown && e.code == Key_B && m_nativePipeline.valid()
		    && m_bentoPipeline.valid())
		{
			m_bento = !m_bento;
		}
	}
	m_windowEvents.clear();

	GfxContext* ctx = Platform_GetGfxContext();

	GfxTextureDesc outputImageDesc = Gfx_GetTextureDesc(m_outputImage);
	const Tuple2i framebufferSize = m_window->getFramebufferSize();
	if (!m_outputImage.valid() || outputImageDesc.getSize2D() != framebufferSize)
	{
		outputImageDesc = GfxTextureDesc::make2D(
		    framebufferSize, GfxFormat_RGBA16_Float, GfxUsageFlags::StorageImage_ShaderResource);

		m_outputImage = Gfx_CreateTexture(outputImageDesc);
		m_traceDescriptors.reset();
	}

	{
		struct Constants
		{
			Tuple2i outputSize;
		};

		Constants* constants = Gfx_BeginUpdateBuffer<Constants>(ctx, m_constantBuffer);
		constants->outputSize = outputImageDesc.getSize2D();
		Gfx_EndUpdateBuffer(ctx, m_constantBuffer);
	}

	GfxMarkerScope markerFrame(ctx, "Frame");

	if (!m_tlas.valid())
	{
		createScene(ctx);
	}

	GfxMarkerScope markerRT(ctx, "Ray Query");
	Gfx_SetComputePipeline(ctx, m_bento ? m_bentoPipeline : m_nativePipeline);
	Gfx_SetConstantBuffer(ctx, 0, m_constantBuffer);
	if (m_bento)
	{
		if (!m_traceDescriptors.valid())
		{
			GfxDescriptorSetDesc desc;
			desc.rwImages               = 1;
			desc.accelerationStructures = 1;
			desc.stageFlags             = GfxStageFlags::Compute;
			m_traceDescriptors          = Gfx_CreateDescriptorSet(desc);
			const GfxTexture               images[]  = {m_outputImage.get()};
			const GfxAccelerationStructure scenes[]  = {m_tlas.get()};
			Gfx_UpdateDescriptorSet(m_traceDescriptors, nullptr, nullptr, nullptr, images, nullptr, scenes);
		}
		Gfx_AddImageBarrier(ctx, m_outputImage, GfxResourceState_General);
		Gfx_SetDescriptors(ctx, 1, m_traceDescriptors);
	}
	else
	{
		Gfx_SetStorageImage(ctx, 0, m_outputImage);
		Gfx_SetAccelerationStructure(ctx, 0, m_tlas);
	}

	const u32 groupSizeX = 8;
	const u32 groupSizeY = 8;
	const u32 dispatchX  = (outputImageDesc.width + groupSizeX - 1) / groupSizeX;
	const u32 dispatchY  = (outputImageDesc.height + groupSizeY - 1) / groupSizeY;
	Gfx_Dispatch(ctx, dispatchX, dispatchY, 1);

	Gfx_AddImageBarrier(ctx, m_outputImage, GfxResourceState_ShaderRead);

	{
		GfxPassDesc passDesc;
		passDesc.flags = GfxPassFlags::ClearAll;
		passDesc.clearColors[0] = ColorRGBA8(11, 22, 33);
		Gfx_BeginPass(ctx, passDesc);

		GfxMarkerScope markerUI(ctx, "UI");

		m_prim->begin2D(m_window->getSize());

		m_prim->setTexture(m_outputImage);
		Box2 rect(Vec2(0.0f), m_window->getSizeFloat());
		m_prim->drawTexturedQuad(rect);

		const bool  canSwitch = m_nativePipeline.valid() && m_bentoPipeline.valid();
		const char* status    = m_bento ? (canSwitch ? "Shader: Bento [B]" : "Shader: Bento")
		                                : (canSwitch ? "Shader: native [B]" : "Shader: native");
		m_font->setScale(2.0f);
		m_font->draw(m_prim, m_window->getSafeArea().m_min + Vec2(10.0f), status);

		m_prim->end2D();

		Gfx_EndPass(ctx);
	}

}

void ExampleRayTracing::createScene(GfxContext* ctx)
{
	DynamicArray<Vec3> vertices;
	vertices.push_back(Vec3(-1, -1, 1) * 0.5f);
	vertices.push_back(Vec3(0, 1, 1) * 0.5f);
	vertices.push_back(Vec3(1, -1, 1) * 0.5f);

	DynamicArray<u32> indices;
	indices.push_back(0);
	indices.push_back(1);
	indices.push_back(2);

	GfxOwn<GfxBuffer> vb = Gfx_CreateBuffer(GfxBufferFlags::RayTracing, GfxFormat::GfxFormat_RGB32_Float, u32(vertices.size()), u32(sizeof(Vec3)), vertices.data());
	GfxOwn<GfxBuffer> ib = Gfx_CreateBuffer(GfxBufferFlags::RayTracing, GfxFormat::GfxFormat_R32_Uint, u32(indices.size()), 4, indices.data());

	DynamicArray<GfxRayTracingGeometryDesc> geometries;
	{
		GfxRayTracingGeometryDesc geometryDesc;
		geometryDesc.indexBuffer  = ib.get();
		geometryDesc.indexFormat  = GfxFormat::GfxFormat_R32_Uint;
		geometryDesc.indexCount   = u32(indices.size());
		geometryDesc.vertexBuffer = vb.get();
		geometryDesc.vertexFormat = GfxFormat::GfxFormat_RGB32_Float;
		geometryDesc.vertexStride = u32(sizeof(Vec3));
		geometryDesc.vertexCount  = u32(vertices.size());
		geometryDesc.isOpaque     = true;
		geometries.push_back(geometryDesc);
	}

	GfxAccelerationStructureDesc blasDesc;
	blasDesc.type         = GfxAccelerationStructureType::BottomLevel;
	blasDesc.geometryCount = u32(geometries.size());
	blasDesc.geometries   = geometries.data();
	m_blas                = Gfx_CreateAccelerationStructure(blasDesc);

	GfxAccelerationStructureDesc tlasDesc;
	tlasDesc.type          = GfxAccelerationStructureType::TopLevel;
	tlasDesc.instanceCount = 1;
	m_tlas                 = Gfx_CreateAccelerationStructure(tlasDesc);

	GfxOwn<GfxBuffer> instanceBuffer = Gfx_CreateBuffer(GfxBufferFlags::Transient | GfxBufferFlags::RayTracing);
	{
		auto instanceData = Gfx_BeginUpdateBuffer<GfxRayTracingInstanceDesc>(ctx, instanceBuffer.get(), tlasDesc.instanceCount);
		instanceData[0].init();
		instanceData[0].accelerationStructureHandle = Gfx_GetAccelerationStructureHandle(m_blas);
		Gfx_EndUpdateBuffer(ctx, instanceBuffer);
	}

	Gfx_BuildAccelerationStructure(ctx, m_blas);
	Gfx_AddFullPipelineBarrier(ctx);

	Gfx_BuildAccelerationStructure(ctx, m_tlas, instanceBuffer);
	Gfx_AddFullPipelineBarrier(ctx);
}
