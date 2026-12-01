# Bento shaders compiled by Shokado: AIR with argument buffers for Metal, SPIR-V otherwise.

set(SHOKADO_DIR "${CMAKE_SOURCE_DIR}/../shokado/.build/debug" CACHE PATH
	"Shokado build directory with bin/ and std.sbc")
find_program(SHOKADO_BTO_C NAMES bto-c HINTS "${SHOKADO_DIR}/bin" NO_DEFAULT_PATH)
find_program(SHOKADO_LLC NAMES skd-llc HINTS "${SHOKADO_DIR}/bin" NO_DEFAULT_PATH)

# rush_shader_bento(<shader> [ENTRY <name>] [SPIRV_OPTIONS <skd-llc option> ...] [DEPENDS <dep> ...])
function(rush_shader_bento shaderName)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "ENTRY" "SPIRV_OPTIONS;DEPENDS")
	if(NOT SHOKADO_BTO_C OR NOT SHOKADO_LLC)
		message(FATAL_ERROR "bto-c or skd-llc was not found in ${SHOKADO_DIR}/bin. Set SHOKADO_DIR.")
	endif()
	if(NOT ARG_ENTRY)
		set(ARG_ENTRY main)
	endif()
	set(bytecode ${CMAKE_CFG_INTDIR}/${shaderName}.sbc)
	if(APPLE AND DEFINED RUSH_RENDER_API AND RUSH_RENDER_API STREQUAL "MTL")
		set(output ${CMAKE_CFG_INTDIR}/${shaderName}.metallib)
		set(target --target=air --argument-buffers)
	else()
		set(output ${CMAKE_CFG_INTDIR}/${shaderName}.bin)
		set(target --target=spirv --env=vulkan1.2 ${ARG_SPIRV_OPTIONS})
	endif()
	add_custom_command(
		OUTPUT ${output}
		BYPRODUCTS ${bytecode}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CFG_INTDIR}
		COMMAND ${SHOKADO_BTO_C} --opt -i ${SHOKADO_DIR} -o ${bytecode} ${CMAKE_CURRENT_SOURCE_DIR}/${shaderName}
		COMMAND ${SHOKADO_LLC} ${target} --entry=${ARG_ENTRY} ${bytecode} -o ${output}
		MAIN_DEPENDENCY ${CMAKE_CURRENT_SOURCE_DIR}/${shaderName}
		DEPENDS ${ARG_DEPENDS} ${SHOKADO_BTO_C} ${SHOKADO_LLC} ${SHOKADO_DIR}/std.sbc
	)
endfunction()
