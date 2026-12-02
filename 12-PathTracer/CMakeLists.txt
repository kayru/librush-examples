rush_add_app(12-PathTracer
	SOURCES
		ExamplePathTracer.h
		ExamplePathTracer.cpp
		Blit.hlsl
		BlitTonemap.hlsl
		PathTracer.rahit
		PathTracer.rchit
		PathTracer.rgen
		PathTracer.rmiss
		PathTracer.comp
		PathTracerDev.comp
		PathTracer.metal
		PathTracerContext.glsl
		PathTracerCore.glsl
		PathTracerSampling.glsl
		PathTracer.bento
	LIBS
		stb
		tiny_obj_loader
		cgltf
)

set(shaderDependencies
	Common.glsl
	ShaderShared.glsl
	PathTracerConstants.glsl
	PathTracerContext.glsl
	PathTracerCore.glsl
	PathTracerSampling.glsl
)

# Metal compiles PathTracer.metal with fast math by default.
rush_shader_bento(PathTracer.bento ENTRIES main dev BTO_OPTIONS --math-flags=all SPIRV_OPTIONS --vk-ray-query)

if(APPLE AND DEFINED RUSH_RENDER_API AND RUSH_RENDER_API STREQUAL "MTL")
	rush_shader_hlsl(Blit.hlsl vs_6_0)
	rush_shader_hlsl(BlitTonemap.hlsl ps_6_0)
	rush_shader_metal(PathTracer.metal DEPENDS ${shaderDependencies})
else()
	rush_shader_hlsl(Blit.hlsl vs_6_0)
	rush_shader_hlsl(BlitTonemap.hlsl ps_6_0)
	rush_shader_glsl(PathTracer.rahit DEPENDS ${shaderDependencies})
	rush_shader_glsl(PathTracer.rchit DEPENDS ${shaderDependencies})
	rush_shader_glsl(PathTracer.rgen DEPENDS ${shaderDependencies})
	rush_shader_glsl(PathTracer.rmiss DEPENDS ${shaderDependencies})
	rush_shader_glsl(PathTracer.comp DEPENDS ${shaderDependencies})
	rush_shader_glsl(PathTracerDev.comp DEPENDS ${shaderDependencies})
endif()
