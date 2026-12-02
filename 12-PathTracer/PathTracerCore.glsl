#ifndef INCLUDED_PATH_TRACER_CORE
#define INCLUDED_PATH_TRACER_CORE

// Include after the backend has declared MaterialConstants, Vertex and the
// PathTracerContext/PtHit/PtPayload types.

// Caller resolves material + index base (firstIndex + primId*3 for SBT geometry,
// primId*3 for inline backends). rayDir is the (normalized) direction of the incoming ray.
SHADER_INLINE void fillPayload(PathTracerContext ctx, PtHit hit, uint indexBase,
	MaterialConstants material, uint bounceIndex, vec3 rayDir, INOUT(PtPayload) pl)
{
	pl.hitT = hit.t;
	pl.coneWidth += hit.t * pl.spreadAngle; // cone width at the hit point

	bool applyNormalMap = bounceIndex <= PT_SCENE(ctx, normalMapBounceLimit);

	vec3 bary = vec3(1.0f - hit.bary.x - hit.bary.y, hit.bary.x, hit.bary.y);

	Vertex v0 = PT_VERTEX(ctx, PT_INDEX(ctx, indexBase + 0u));
	Vertex v1 = PT_VERTEX(ctx, PT_INDEX(ctx, indexBase + 1u));
	Vertex v2 = PT_VERTEX(ctx, PT_INDEX(ctx, indexBase + 2u));

	vec3 p0 = PT_VTX_POS(v0);
	vec3 p1 = PT_VTX_POS(v1);
	vec3 p2 = PT_VTX_POS(v2);

	vec3 normal = normalize(PT_VTX_NRM(v0) * bary.x + PT_VTX_NRM(v1) * bary.y + PT_VTX_NRM(v2) * bary.z);
	vec3 edgeCross = cross(p1 - p0, p2 - p0);
	pl.geoNormal = normalize(edgeCross);

	vec2 uv0 = PT_VTX_UV(v0);
	vec2 uv1 = PT_VTX_UV(v1);
	vec2 uv2 = PT_VTX_UV(v2);
	vec2 uv = uv0 * bary.x + uv1 * bary.y + uv2 * bary.z;
	pl.texcoord = uv;

	// Ray-cone texture LOD (Ray Tracing Gems ch. 20); the per-texture 0.5*log2(w*h) term is baked
	// into the material as *LodBias.
	bool useTextureLod = (PT_SCENE(ctx, flags) & PT_FLAG_USE_TEXTURE_LOD) != 0u;
	float triangleLod = 0.0f;
	if (useTextureLod)
	{
		vec2 duv1 = uv1 - uv0;
		vec2 duv2 = uv2 - uv0;
		float uvArea = abs(duv1.x * duv2.y - duv1.y * duv2.x);
		// Positions are object-space; coneWidth/hitT are world-space, so scale the area to match.
		float ws = PT_SCENE(ctx, worldScale);
		float worldArea = ws * ws * length(edgeCross);
		triangleLod = 0.5f * log2(max(uvArea, 1e-20f) / max(worldArea, 1e-20f))
			+ log2(max(pl.coneWidth, 1e-20f))
			- log2(max(abs(dot(pl.geoNormal, rayDir)), 0.05f)); // grazing hits need finer mips
	}

	vec4 albedoSample = vec4(1.0f);
	vec4 specularSample = vec4(1.0f);
	if (material.albedoTextureId < PT_MAX_TEXTURES)
	{
		float lod = useTextureLod ? triangleLod + material.albedoLodBias : 0.0f;
		albedoSample = PT_TEXTURE(ctx, material.albedoTextureId, uv, lod);
	}
	if (material.specularTextureId < PT_MAX_TEXTURES)
	{
		float lod = useTextureLod ? triangleLod + material.specularLodBias : 0.0f;
		specularSample = PT_TEXTURE(ctx, material.specularTextureId, uv, lod);
	}

	if (material.materialMode == PT_MATERIAL_MODE_PBR_METALLIC_ROUGHNESS)
	{
		pl.baseColor = albedoSample.xyz * material.albedoFactor.xyz;
		pl.metalness = material.metallicFactor * specularSample.z;
		pl.roughness = material.roughnessFactor * specularSample.y;
	}
	else
	{
		pl.metalness = max3(specularSample.xyz * material.specularFactor.xyz);
		pl.roughness = 1.0f - specularSample.w * material.roughnessFactor;
		pl.baseColor = mix(albedoSample.xyz * material.albedoFactor.xyz,
			specularSample.xyz * material.specularFactor.xyz, pl.metalness);
	}

	pl.emission = material.emissiveFactor.xyz;
	pl.reflectance = material.reflectance;
	pl.shadingNormal = normal;
	pl.normal = normal;
	pl.tangent = vec3(0.0f);
	pl.bitangent = vec3(0.0f);

	vec4 tangent = PT_VTX_TAN(v0) * bary.x + PT_VTX_TAN(v1) * bary.y + PT_VTX_TAN(v2) * bary.z;
	float tangentLen = length(tangent.xyz);
	bool hasTangent = false;
	bool hasBitangent = false;
	if (tangentLen > 1e-5f)
	{
		vec3 tanU = tangent.xyz / tangentLen;
		vec3 tanV = cross(pl.shadingNormal, tanU) * tangent.w;
		float bitangentLen = length(tanV);
		if (bitangentLen > 1e-5f)
		{
			tanV = tanV / bitangentLen;
			hasBitangent = true;
		}
		pl.tangent = tanU;
		pl.bitangent = tanV;
		hasTangent = true;
	}

	bool useNormalMapping = applyNormalMap
		&& (PT_SCENE(ctx, flags) & PT_FLAG_USE_NORMAL_MAPPING) != 0u
		&& material.normalTextureId != 0u
		&& material.normalTextureId < PT_MAX_TEXTURES;
	if (useNormalMapping && hasTangent && hasBitangent)
	{
		float lod = useTextureLod ? triangleLod + material.normalLodBias : 0.0f;
		vec3 normalSample = PT_TEXTURE(ctx, material.normalTextureId, uv, lod).xyz * 2.0f - 1.0f;
		normalSample.z = sqrt(max(0.0f, 1.0f - normalSample.x * normalSample.x - normalSample.y * normalSample.y));
		mat3 basis = mat3(pl.tangent, pl.bitangent, pl.normal);
		pl.normal = normalize(basis * normalSample);
	}

	if (!hit.frontFacing)
	{
		pl.shadingNormal = -pl.shadingNormal;
		pl.normal = -pl.normal;
		pl.geoNormal = -pl.geoNormal;
		pl.tangent = -pl.tangent;
		pl.bitangent = -pl.bitangent;
	}
}

// Everything below is the render loop, only needed by configs that trace from the kernel.
#ifdef PT_HAS_RENDER_LOOP

SHADER_INLINE vec3 encodeSignedVector(vec3 v)
{
	float len = length(v);
	if (len < 1e-5f)
	{
		return vec3(0.5f);
	}
	return v / len * 0.5f + 0.5f;
}

SHADER_INLINE vec3 debugVisColor(uint mode, PtPayload payload, vec2 uv)
{
	switch (mode)
	{
	case PT_DEBUG_VIS_ALBEDO:         return payload.baseColor;
	case PT_DEBUG_VIS_GEO_NORMAL:     return encodeSignedVector(payload.geoNormal);
	case PT_DEBUG_VIS_SHADING_NORMAL: return encodeSignedVector(payload.shadingNormal);
	case PT_DEBUG_VIS_NORMAL_MAPPED:  return encodeSignedVector(payload.normal);
	case PT_DEBUG_VIS_TANGENT:        return encodeSignedVector(payload.tangent);
	case PT_DEBUG_VIS_BITANGENT:      return encodeSignedVector(payload.bitangent);
	case PT_DEBUG_VIS_METALNESS:      return vec3(payload.metalness);
	case PT_DEBUG_VIS_ROUGHNESS:      return vec3(payload.roughness);
	case PT_DEBUG_VIS_UV:             return vec3(fract(uv.x), fract(uv.y), 0.0f);
	default:                          return vec3(0.0f);
	}
}

// Envmap-space direction -> world direction (the inverse maps world -> envmap-space below).
SHADER_INLINE vec3 envmapToWorld(PathTracerContext ctx, vec3 dir)
{
	return dir * toMat3(PT_SCENE(ctx, matEnvmapTransform));
}

SHADER_INLINE vec3 worldToEnvmap(PathTracerContext ctx, vec3 dir)
{
	return toMat3(PT_SCENE(ctx, matEnvmapTransform)) * dir;
}

SHADER_INLINE LightSample sampleEnvmap(PathTracerContext ctx, vec3 envmapDir)
{
	vec4 s = PT_ENVMAP(ctx, cartesianToLatLongTexcoord(envmapDir));
	LightSample r;
	r.w = envmapToWorld(ctx, envmapDir);
	r.value = s.xyz;
	r.pdfW = s.w;
	return r;
}

SHADER_INLINE vec2 envMapPixelIndexToTexcoord(PathTracerContext ctx, uint idx, vec2 jitter)
{
	ivec2 envmapSize = PT_SCENE(ctx, envmapSize);
	uint x = idx % uint(envmapSize.x);
	uint y = idx / uint(envmapSize.x);
	return (vec2(float(x), float(y)) + jitter) / vec2(envmapSize);
}

SHADER_INLINE vec2 importanceSampleSkyLightTexcoord(PathTracerContext ctx, INOUT(SamplerState) smp)
{
	ivec2 envmapSize = PT_SCENE(ctx, envmapSize);
	if (envmapSize.x <= 0 || envmapSize.y <= 0 || !PT_ENVDIST_VALID(ctx))
	{
		return cartesianToLatLongTexcoord(vec3(0.0f, 1.0f, 0.0f));
	}

	uint texelCount = uint(envmapSize.x * envmapSize.y);
	uint i = samplerNextUint(smp) % texelCount;
	EnvmapCell entry = PT_ENVDIST(ctx, i);
	vec2 jitter = samplerNext2D(ctx, smp);

	uint chosen = (samplerNext1D(ctx, smp) <= entry.p) ? i : entry.i;
	return envMapPixelIndexToTexcoord(ctx, chosen, jitter);
}

SHADER_INLINE LightSample importanceSampleEnvmap(PathTracerContext ctx, INOUT(SamplerState) smp)
{
	vec2 uv = importanceSampleSkyLightTexcoord(ctx, smp);
	vec4 s = PT_ENVMAP(ctx, uv);
	LightSample r;
	r.w = envmapToWorld(ctx, latLongTexcoordToCartesian(uv));
	r.value = s.xyz;
	r.pdfW = s.w;
	return r;
}

// Single rectangular area light (Cornell-style ceiling emitter). The emitter geometry carries the
// same radiance as a material, so BSDF-sampled paths that hit it and light-sampled NEE agree under MIS.

struct AreaLightSample
{
	vec3  wi;       // shading point -> sampled light point
	float dist;
	float pdfW;     // solid-angle pdf
	vec3  emission;
	bool  valid;
};

SHADER_INLINE vec3 areaLightGeoNormal(PathTracerContext ctx)
{
	return normalize(cross(PT_SCENE(ctx, areaLightEdgeU).xyz, PT_SCENE(ctx, areaLightEdgeV).xyz));
}

SHADER_INLINE float areaLightArea(PathTracerContext ctx)
{
	return length(cross(PT_SCENE(ctx, areaLightEdgeU).xyz, PT_SCENE(ctx, areaLightEdgeV).xyz));
}

// Solid-angle pdf of reaching the light along `dir` at distance `dist` (two-sided emitter).
SHADER_INLINE float areaLightPdfW(PathTracerContext ctx, vec3 dir, float dist)
{
	float area = areaLightArea(ctx);
	float cosL = abs(dot(areaLightGeoNormal(ctx), dir));
	if (area <= 0.0f || cosL <= 1e-6f)
	{
		return 0.0f;
	}
	return (dist * dist) / (area * cosL);
}

SHADER_INLINE AreaLightSample sampleAreaLight(PathTracerContext ctx, vec3 shadePoint, INOUT(SamplerState) smp)
{
	vec2 uv = samplerNext2D(ctx, smp);
	vec3 onLight = PT_SCENE(ctx, areaLightOrigin).xyz
		+ uv.x * PT_SCENE(ctx, areaLightEdgeU).xyz
		+ uv.y * PT_SCENE(ctx, areaLightEdgeV).xyz;
	vec3 d = onLight - shadePoint;
	AreaLightSample r;
	r.dist = length(d);
	r.wi = r.dist > 0.0f ? d / r.dist : vec3(0.0f, 1.0f, 0.0f);
	r.pdfW = areaLightPdfW(ctx, r.wi, r.dist);
	r.emission = PT_SCENE(ctx, areaLightEmission).xyz;
	r.valid = r.pdfW > 0.0f;
	return r;
}

// Inline configs (Metal kernel, Vulkan ray query) resolve the material from the per-triangle
// index buffer via the PT_* macros; SBT configs get it from the hit-group shader record instead.
#ifdef PT_INLINE_TRACING
SHADER_INLINE MaterialConstants resolveMaterial(PathTracerContext ctx, uint primId)
{
	MaterialConstants material;
	material.albedoFactor = vec4(1.0f);
	material.specularFactor = vec4(1.0f);
	material.emissiveFactor = vec4(0.0f);
	material.albedoTextureId = 0u;
	material.specularTextureId = 0u;
	material.normalTextureId = 0u;
	material.firstIndex = 0u;
	material.alphaMode = 0u;
	material.metallicFactor = 1.0f;
	material.roughnessFactor = 1.0f;
	material.reflectance = 0.04f;
	material.materialMode = PT_MATERIAL_MODE_PBR_METALLIC_ROUGHNESS;
	material.alphaCutoff = 0.0f;

	uint materialIndex = 0u;
	if (PT_HAS_MATERIAL_INDICES(ctx))
	{
		materialIndex = PT_MATERIAL_INDEX(ctx, primId);
	}
	if (PT_HAS_MATERIALS(ctx))
	{
		material = PT_MATERIAL(ctx, materialIndex);
	}
	return material;
}

// The masked instance holds the triangles after the opaque ones and has the first as its id.
SHADER_INLINE uint triangleOf(uint primId, uint instanceId)
{
	return primId + instanceId;
}

SHADER_INLINE bool alphaTestPasses(PathTracerContext ctx, uint triangle, vec2 bary)
{
	MaterialConstants material = resolveMaterial(ctx, triangle);
	vec2 uv0 = PT_VTX_UV(PT_VERTEX(ctx, PT_INDEX(ctx, triangle * 3u + 0u)));
	vec2 uv1 = PT_VTX_UV(PT_VERTEX(ctx, PT_INDEX(ctx, triangle * 3u + 1u)));
	vec2 uv2 = PT_VTX_UV(PT_VERTEX(ctx, PT_INDEX(ctx, triangle * 3u + 2u)));
	vec2 uv = uv0 * (1.0f - bary.x - bary.y) + uv1 * bary.x + uv2 * bary.y;
	float texel = material.albedoTextureId < PT_MAX_TEXTURES
		? PT_TEXTURE(ctx, material.albedoTextureId, uv, 0.0f).w
		: 1.0f;
	return texel * material.albedoFactor.w >= material.alphaCutoff;
}
#endif

// Trace wrappers: closest hit (fills payload) and any hit (shadow). One pair per config.
#ifdef __METAL_VERSION__

typedef intersection_query<triangle_data, instancing> PtQuery;

SHADER_INLINE PtHit ptTraverse(PathTracerContext ctx, PtRay r, bool anyHit, bool opaque)
{
	intersection_params params;
	params.assume_geometry_type(geometry_type::triangle);
	params.set_triangle_cull_mode(triangle_cull_mode::none);
	params.accept_any_intersection(anyHit);
	if (opaque)
	{
		params.force_opacity(forced_opacity::opaque);
	}

	ray mr;
	mr.origin = r.origin;
	mr.direction = r.direction;
	mr.min_distance = r.minT;
	mr.max_distance = r.maxT;

	PtQuery q;
	q.reset(mr, ctx.s0->tlas, params);
	while (q.next())
	{
		uint triangle = triangleOf(q.get_candidate_primitive_id(), q.get_candidate_user_instance_id());
		if (alphaTestPasses(ctx, triangle, q.get_candidate_triangle_barycentric_coord()))
		{
			q.commit_triangle_intersection();
		}
	}

	PtHit hit;
	hit.valid = q.get_committed_intersection_type() != intersection_type::none;
	hit.t = q.get_committed_distance();
	hit.primId = triangleOf(q.get_committed_primitive_id(), q.get_committed_user_instance_id());
	hit.bary = q.get_committed_triangle_barycentric_coord();
	hit.frontFacing = q.is_committed_triangle_front_facing();
	return hit;
}

// Opacity known when compiled keeps the faster traversal of opaque scenes on Apple GPUs.
SHADER_INLINE PtHit ptTraceScene(PathTracerContext ctx, PtRay r, bool anyHit)
{
	if (PT_SCENE(ctx, hasMaskedInstance) == 0u)
	{
		return ptTraverse(ctx, r, anyHit, true);
	}
	return ptTraverse(ctx, r, anyHit, false);
}

SHADER_INLINE bool ptTraceFill(PathTracerContext ctx, PtRay r, uint bounceIndex, INOUT(PtPayload) pl)
{
	PtHit hit = ptTraceScene(ctx, r, false);
	if (!hit.valid)
	{
		return false;
	}
	fillPayload(ctx, hit, hit.primId * 3u, resolveMaterial(ctx, hit.primId), bounceIndex, r.direction, pl);
	return true;
}

SHADER_INLINE bool ptTraceShadow(PathTracerContext ctx, PtRay r)
{
	return ptTraceScene(ctx, r, true).valid;
}

#elif defined(PT_CONFIG_RAYQUERY)

PtHit ptTraverse(PathTracerContext ctx, PtRay r, uint flags)
{
	rayQueryEXT rq;
	rayQueryInitializeEXT(rq, TLAS, flags, 0xFFu, r.origin, r.minT, r.direction, r.maxT);
	while (rayQueryProceedEXT(rq))
	{
		uint triangle = triangleOf(uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false)),
			uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)));
		if (alphaTestPasses(ctx, triangle, rayQueryGetIntersectionBarycentricsEXT(rq, false)))
		{
			rayQueryConfirmIntersectionEXT(rq);
		}
	}

	PtHit hit;
	hit.valid = rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT;
	hit.t = rayQueryGetIntersectionTEXT(rq, true);
	hit.primId = triangleOf(uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true)),
		uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true)));
	hit.bary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
	hit.frontFacing = rayQueryGetIntersectionFrontFaceEXT(rq, true);
	return hit;
}

PtHit ptTraceScene(PathTracerContext ctx, PtRay r, uint flags)
{
	if (PT_SCENE(ctx, hasMaskedInstance) == 0u)
	{
		return ptTraverse(ctx, r, flags | gl_RayFlagsOpaqueEXT);
	}
	return ptTraverse(ctx, r, flags);
}

bool ptTraceFill(PathTracerContext ctx, PtRay r, uint bounceIndex, INOUT(PtPayload) pl)
{
	PtHit hit = ptTraceScene(ctx, r, gl_RayFlagsNoneEXT);
	if (!hit.valid)
	{
		return false;
	}
	fillPayload(ctx, hit, hit.primId * 3u, resolveMaterial(ctx, hit.primId), bounceIndex, r.direction, pl);
	return true;
}

bool ptTraceShadow(PathTracerContext ctx, PtRay r)
{
	return ptTraceScene(ctx, r, gl_RayFlagsTerminateOnFirstHitEXT).valid;
}

#elif defined(PT_CONFIG_SBT_RAYGEN)

bool ptTraceFill(PathTracerContext ctx, PtRay r, uint bounceIndex, INOUT(PtPayload) pl)
{
	sbtPayload.hitT = 0.0;
	sbtPayload.bounceIndex = bounceIndex;
	sbtPayload.coneWidth = pl.coneWidth;
	sbtPayload.spreadAngle = pl.spreadAngle;
	traceRayEXT(TLAS, gl_RayFlagsOpaqueEXT, 0xFFu, 0u, 1u, 0u,
		r.origin, r.minT, r.direction, r.maxT, 0);
	pl = sbtPayload;
	return sbtPayload.hitT >= 0.0;
}

bool ptTraceShadow(PathTracerContext ctx, PtRay r)
{
	float savedHitT = sbtPayload.hitT;
	sbtPayload.hitT = 0.0;
	traceRayEXT(TLAS,
		gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsSkipClosestHitShaderEXT,
		0xFFu, 0u, 1u, 0u,
		r.origin, r.minT, r.direction, r.maxT, 0);
	bool isHit = sbtPayload.hitT >= 0.0;
	sbtPayload.hitT = savedHitT;
	return isHit;
}

#endif

// Entry point sets up the context; this reads/writes the output image and focus buffer.
SHADER_INLINE void ptRenderPixel(PathTracerContext ctx, ivec2 pixelIndex)
{
	const bool useDebugFurnace = false;
	const bool useDebugReflections = false;
	const bool useDirectLighting = true;
	const bool useIndirectSpecular = true;
	const bool useRoughnessBias = true;
	const bool visNormal = false;

	// Default kernel bakes the common config to constants; PT_DEV_FEATURES makes these runtime flags.
#ifdef PT_DEV_FEATURES
	bool useRussianRoulette = (PT_SCENE(ctx, flags) & PT_FLAG_USE_RUSSIAN_ROULETTE) != 0u;
#else
	const bool useRussianRoulette = true;
#endif

	ivec2 outputSize = PT_SCENE(ctx, outputSize);
	vec2 pixelUV = vec2(pixelIndex) / vec2(outputSize);

	SamplerState smp = samplerInit(ctx, uvec2(pixelIndex),
		PT_SCENE(ctx, frameIndex) + PT_SCENE(ctx, sampleFrameOffset), PT_SCENE(ctx, samplerMode));
	vec2 pixelJitter = (samplerNext2D(ctx, smp) - 0.5f) / vec2(outputSize);

	vec3 result = vec3(0.0f);
	vec3 throughput = vec3(1.0f);

	PtRay primaryRay;
	primaryRay.minT = 0.0f;
	primaryRay.maxT = 1e9f;
	primaryRay.origin = PT_SCENE(ctx, cameraPosition).xyz;
	primaryRay.direction = getCameraViewVector(pixelUV + pixelJitter, PT_SCENE(ctx, matView), PT_SCENE(ctx, matProj));

	if ((PT_SCENE(ctx, flags) & PT_FLAG_USE_DEPTH_OF_FIELD) != 0u)
	{
		float denom = dot(PT_SCENE(ctx, matView)[2].xyz, primaryRay.direction);
		vec3 focusPoint = primaryRay.origin + primaryRay.direction * (PT_SCENE(ctx, focusDistance) / denom);
		vec2 apertureSample = sampleConcentricDisk(samplerNext2D(ctx, smp)) * 0.5f;
		primaryRay.origin += (PT_SCENE(ctx, matView)[0].xyz * apertureSample.x
			+ PT_SCENE(ctx, matView)[1].xyz * apertureSample.y) * PT_SCENE(ctx, apertureSize);
		primaryRay.direction = normalize(focusPoint - primaryRay.origin);
	}

	uint maxPathLength = useDebugFurnace ? 2u : 5u;
	float scatterPdfW = 1e9f;
	float roughnessBias = 0.0f;
#ifdef PT_DEV_FEATURES
	bool useEnvmap = (PT_SCENE(ctx, flags) & PT_FLAG_USE_ENVMAP) != 0u;
	bool useAreaLight = (PT_SCENE(ctx, flags) & PT_FLAG_USE_AREA_LIGHT) != 0u;
	bool debugSimple = (PT_SCENE(ctx, flags) & PT_FLAG_DEBUG_SIMPLE_SHADING) != 0u;
	bool debugHitMask = (PT_SCENE(ctx, flags) & PT_FLAG_DEBUG_HIT_MASK) != 0u;
	uint debugVisMode = PT_SCENE(ctx, debugVisMode);
	bool debugVisEnabled = debugVisMode != PT_DEBUG_VIS_NONE;
	bool showFocalPlane = (PT_SCENE(ctx, flags) & PT_FLAG_DEBUG_FOCAL_PLANE) != 0u;
	bool skipAccum = (PT_SCENE(ctx, flags) & PT_FLAG_DEBUG_DISABLE_ACCUMULATION) != 0u;
#else
	// Baked config; must match PT_FAST_KERNEL_FLAGS (PathTracerConstants.glsl).
	const bool useEnvmap = false;
	const bool useAreaLight = false;
	const bool debugSimple = false;
	const bool debugHitMask = false;
	const uint debugVisMode = PT_DEBUG_VIS_NONE;
	const bool debugVisEnabled = false;
	const bool showFocalPlane = false;
	const bool skipAccum = false;
#endif
	float focalOverlay = 0.0f;
	float primaryDepth = -1.0f; // primary-hit depth for the focus feedback buffer

	// Ray cone for texture LOD: one pixel wide at the camera, grows with distance and roughness.
	float coneWidth = 0.0f;
	float coneSpreadAngle = PT_SCENE(ctx, pixelSpreadAngle);

	// Single-bounce debug visualisations (hit mask / simple shading / G-buffer channels).
	if (debugSimple || debugHitMask || debugVisEnabled)
	{
		PtPayload payload;
		payload.coneWidth = coneWidth;
		payload.spreadAngle = coneSpreadAngle;
		bool isHit = ptTraceFill(ctx, primaryRay, 0u, payload);
		if (debugHitMask)
		{
			vec3 maskColor = isHit ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f);
			PT_OUTPUT_WRITE(ctx, pixelIndex, maskColor);
			return;
		}

		vec3 simpleColor = vec3(0.0f);
		if (!isHit)
		{
			if (debugSimple)
			{
				simpleColor = useEnvmap
					? sampleEnvmap(ctx, worldToEnvmap(ctx, primaryRay.direction)).value
					: getSkyColor(primaryRay.direction);
				if ((PT_SCENE(ctx, flags) & PT_FLAG_USE_NEUTRAL_BACKGROUND) != 0u)
				{
					simpleColor = vec3(0.25f);
				}
			}
		}
		else
		{
			simpleColor = debugVisEnabled ? debugVisColor(debugVisMode, payload, payload.texcoord) : payload.baseColor;
		}

		if (!skipAccum)
		{
			float frame = float(PT_SCENE(ctx, frameIndex));
			simpleColor = (PT_OUTPUT_READ(ctx, pixelIndex) * frame + simpleColor) / (frame + 1.0f);
		}
		PT_OUTPUT_WRITE(ctx, pixelIndex, simpleColor);
		return;
	}

	for (uint i = 0u; i <= maxPathLength; ++i)
	{
		// Terminal bounce: only a miss (or a direct emitter hit) contributes.
		if (i == maxPathLength && !useDebugFurnace)
		{
			if (useAreaLight)
			{
				// Closed box lit only by its emitter: a full trace is needed to catch a light hit;
				// everything else (walls, escaped rays) contributes nothing at the terminal vertex.
				PtPayload tpl;
				tpl.coneWidth = coneWidth;
				tpl.spreadAngle = coneSpreadAngle;
				if (ptTraceFill(ctx, primaryRay, i, tpl) && max3(tpl.emission) > 0.0f)
				{
					float lightPdfW = areaLightPdfW(ctx, primaryRay.direction, tpl.hitT);
					result += throughput * tpl.emission * powerHeuristic(scatterPdfW, lightPdfW);
				}
				break;
			}
			if (!ptTraceShadow(ctx, primaryRay))
			{
				if (useEnvmap)
				{
					LightSample ls = sampleEnvmap(ctx, worldToEnvmap(ctx, primaryRay.direction));
					result += throughput * ls.value * powerHeuristic(scatterPdfW, ls.pdfW);
				}
				else
				{
					result += throughput * getSkyColor(primaryRay.direction);
				}
			}
			break;
		}

		PtPayload payload;
		payload.coneWidth = coneWidth;
		payload.spreadAngle = coneSpreadAngle;
		bool isHit = ptTraceFill(ctx, primaryRay, i, payload);

		if (useDebugFurnace && i > 0u)
		{
			isHit = false;
		}

		if (isHit)
		{
			coneWidth = payload.coneWidth;
			if (useRoughnessBias)
			{
				// Path roughening ("Avoiding Caustic Paths", Arnold), keeps fireflies down.
				payload.roughness = max(payload.roughness, roughnessBias);
				roughnessBias = payload.roughness;
			}
			if (useAreaLight && max3(payload.emission) > 0.0f)
			{
				// BSDF-sampled ray landed on the emitter; MIS against the light-sampling estimator.
				float lightPdfW = areaLightPdfW(ctx, primaryRay.direction, payload.hitT);
				result += throughput * payload.emission * powerHeuristic(scatterPdfW, lightPdfW);
			}
			if (i == 0u)
			{
				float hitDepth = payload.hitT * dot(PT_SCENE(ctx, matView)[2].xyz, primaryRay.direction);
				primaryDepth = hitDepth;
				if (showFocalPlane)
				{
					focalOverlay = focalPlaneOverlay(hitDepth, PT_SCENE(ctx, focusDistance), PT_SCENE(ctx, apertureSize),
						PT_SCENE(ctx, focalLength), PT_SCENE(ctx, cameraSensorSize).x,
						float(PT_SCENE(ctx, outputSize).x), PT_SCENE(ctx, focalPlaneFalloffPx));
				}
			}
		}

		if (!isHit)
		{
			if (useAreaLight)
			{
				// Emitter-only lighting: rays that escape the box carry no environment radiance.
				break;
			}
			if (i == 0u && (PT_SCENE(ctx, flags) & PT_FLAG_USE_NEUTRAL_BACKGROUND) != 0u)
			{
				result = vec3(0.25f);
			}
			else if (useEnvmap)
			{
				LightSample ls = sampleEnvmap(ctx, worldToEnvmap(ctx, primaryRay.direction));
				float misWeight = powerHeuristic(scatterPdfW, ls.pdfW);
				result += throughput * ls.value * misWeight;
			}
			else
			{
				result += throughput * getSkyColor(primaryRay.direction);
			}
			break;
		}

		if (visNormal)
		{
			result = payload.normal * 0.5f + 0.5f;
			break;
		}

		if (useDebugFurnace)
		{
			payload.baseColor = vec3(1.0f);
		}
		if (useDebugReflections && i == 0u)
		{
			payload.baseColor = vec3(1.0f);
		}

		vec3 N = normalize(payload.normal);
		vec3 V = -primaryRay.direction;

		Surface surf = unpackSurface(payload.baseColor, payload.metalness, payload.roughness, payload.reflectance);
		vec3 diffuseColor = surf.diffuseColor;
		vec3 specularColor = surf.specularColor;
		float linearRoughness = surf.linearRoughness;

		if (useDirectLighting && !useDebugFurnace && (!useDebugReflections || i > 0u))
		{
			if (useAreaLight)
			{
				// Next-event estimation to the rectangular emitter, MIS-weighted against BSDF sampling.
				vec3 shadePoint = primaryRay.origin + primaryRay.direction * payload.hitT;
				shadePoint += payload.geoNormal * max3(abs(shadePoint)) * 1e-4f;

				AreaLightSample als = sampleAreaLight(ctx, shadePoint, smp);
				float NoL = dot(N, als.wi);
				if (als.valid && NoL > 0.0f)
				{
					PtRay shadowRay;
					shadowRay.origin = shadePoint;
					shadowRay.direction = als.wi;
					shadowRay.minT = 0.0f;
					shadowRay.maxT = als.dist * (1.0f - 1e-3f); // stop short of the light surface

					if (!ptTraceShadow(ctx, shadowRay))
					{
						vec3 L = als.wi;
						vec3 H = normalize(V + L);
						float NoH = max(0.0f, dot(N, H));
						float LoH = max(0.0f, dot(L, H));
						float VoH = max(0.0f, dot(V, H));

						// Diffuse lobe: BRDF diffuseColor/PI; sampling pdf 1/PI matches the scatter path.
						float diffusePdfW = 1.0f / M_PI;
						vec3 diffuseFcos = diffuseColor * (1.0f / M_PI) * NoL;
						result += throughput * als.emission * diffuseFcos
							* powerHeuristic(als.pdfW, diffusePdfW) / als.pdfW;

						// Specular lobe: f*cos = F * G1(NoL) * pdf_spec, matching the VNDF scatter weight.
						float sD = D_GGX(linearRoughness, NoH);
						float specPdfW = VoH > 0.0f ? sD * NoH / (4.0f * VoH) : 0.0f;
						vec3 sF = F_Schlick(specularColor, 1.0f, LoH);
						vec3 specFcos = sF * G1_Smith(linearRoughness, NoL) * specPdfW;
						result += throughput * als.emission * specFcos
							* powerHeuristic(als.pdfW, specPdfW) / als.pdfW;
					}
				}
			}
			else
			{
				vec3 L = vec3(0.0f, 0.0f, 1.0f);
				vec3 lightColor = vec3(0.0f);
				float lightPdfW = 0.0f;

				if (useEnvmap)
				{
					LightSample ls = importanceSampleEnvmap(ctx, smp);
					L = ls.w;
					lightColor = ls.value;
					lightPdfW = ls.pdfW;
				}
				else
				{
					L = getSunDirection();
					lightColor = getSunColor();
					lightPdfW = 1.0f;
				}

				PtRay shadowRay;
				shadowRay.origin = primaryRay.origin + primaryRay.direction * payload.hitT;
				shadowRay.origin += payload.geoNormal * max3(abs(shadowRay.origin)) * 1e-4f;
				shadowRay.direction = L;
				shadowRay.minT = 0.0f;
				shadowRay.maxT = 1e9f;

				float NoL = dot(N, L);
				if (NoL > 0.0f && lightPdfW > 0.0f && !ptTraceShadow(ctx, shadowRay))
				{
					vec3 H = normalize(V + L);
					float NoH = max(0.0f, dot(N, H));
					float LoH = max(0.0f, dot(L, H));
					float VoH = max(0.0f, dot(V, H));

					float sD = D_GGX(linearRoughness, NoH);
					float sG = G1_Smith(linearRoughness, NoL);
					vec3 sF = F_Schlick(specularColor, 1.0f, LoH);

					float denom = 4.0f * VoH;
					float brdfPdfW = denom > 0.0f ? sD * NoH / denom : 0.0f;
					vec3 brdf = sD * sG * sF;

					float misWeight = useEnvmap ? powerHeuristic(lightPdfW, brdfPdfW) : 1.0f;
					result += throughput * lightColor * brdf * misWeight / (lightPdfW * 2.0f);

					float diffusePdfW = 1.0f / M_PI;
					vec3 diffuseBrdf = diffuseColor * NoL;
					misWeight = useEnvmap ? powerHeuristic(lightPdfW, diffusePdfW) : 1.0f;
					result += throughput * lightColor * diffuseBrdf * misWeight / (lightPdfW * 2.0f);
				}
			}
		}

		// Generate next ray.
		primaryRay.origin = primaryRay.origin + primaryRay.direction * payload.hitT;
		primaryRay.origin += payload.geoNormal * max3(abs(primaryRay.origin)) * 1e-4f;

		vec2 reflectionSampleUV = samplerNext2D(ctx, smp);

		// Select the scatter lobe by its actual energy (unbiased) rather than raw metalness; this
		// stops over-sampling the weak specular lobe on diffuse surfaces, cutting firefly variance.
		float specLum = max3(specularColor);
		float diffLum = max3(diffuseColor);
		float specularProbability = useIndirectSpecular ? clamp(specLum / max(specLum + diffLum, 1e-4f), 0.05f, 0.95f) : 0.0f;
		bool isSpecular = samplerNext1D(ctx, smp) <= specularProbability;

		if (isSpecular)
		{
			mat3 basis = makeOrthonormalBasis(N);
			vec3 Vb = V * basis;
			vec3 H = normalize(basis * importanceSampleDGGXVNDF(reflectionSampleUV, linearRoughness, Vb));
			vec3 L = reflect(-V, H);

			float NoL = max(0.0f, dot(N, L));
			float NoH = max(0.0f, dot(N, H));
			float LoH = max(0.0f, dot(L, H));
			float VoH = max(0.0f, dot(V, H));

			float sD = D_GGX(linearRoughness, NoH);
			float sG = G1_Smith(linearRoughness, NoL);
			vec3 sF = F_Schlick(specularColor, 1.0f, LoH);

			throughput *= sF * sG;
			throughput /= specularProbability;

			primaryRay.direction = L;
			float denom = 4.0f * VoH;
			scatterPdfW = denom > 0.0f ? sD * NoH / denom : 0.0f;
		}
		else
		{
			throughput *= useIndirectSpecular ? diffuseColor : payload.baseColor;
			throughput /= (1.0f - specularProbability);

			primaryRay.direction = safeNormalize(N + mapToUniformSphere(reflectionSampleUV));
			scatterPdfW = 1.0f / M_PI;
		}

		// Widen the cone with the scattering lobe; texture detail past a rough bounce is invisible.
		coneSpreadAngle += isSpecular ? 0.25f * linearRoughness : 0.35f;

		if (useRussianRoulette && i >= 1u)
		{
			float survival = clamp(max3(throughput), 0.05f, 1.0f);
			if (samplerNext1D(ctx, smp) > survival)
			{
				break;
			}
			throughput /= survival;
		}
	}

	if (showFocalPlane)
	{
		result = mix(result, vec3(1.0f, 0.0f, 0.0f), focalOverlay);
	}

	ivec2 focusPick = PT_SCENE(ctx, focusPickPixel);
	if (focusPick.x >= 0 && pixelIndex.x == focusPick.x && pixelIndex.y == focusPick.y)
	{
		PT_FOCUS_WRITE(ctx, primaryDepth);
	}

	float frame = float(PT_SCENE(ctx, frameIndex));
	if (!skipAccum && frame > 0.0f)
	{
		result = mix(PT_OUTPUT_READ(ctx, pixelIndex), result, 1.0f / (frame + 1.0f));
	}
	PT_OUTPUT_WRITE(ctx, pixelIndex, result);
}

#endif // PT_HAS_RENDER_LOOP

#endif // INCLUDED_PATH_TRACER_CORE
