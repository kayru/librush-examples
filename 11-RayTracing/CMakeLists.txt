rush_add_app(11-RayTracing
	SOURCES
		ExampleRayTracing.h
		ExampleRayTracing.cpp
		RayQuery.hlsl
		RayQuery.bento
)

rush_shader_hlsl(RayQuery.hlsl cs_6_5)
rush_shader_bento(RayQuery.bento SPIRV_OPTIONS --vk-ray-query)
