# Bento shaders compiled by Shokado: AIR with argument buffers for Metal, SPIR-V otherwise.

set(SHOKADO_DIR "${CMAKE_SOURCE_DIR}/../shokado/.build/debug" CACHE PATH
	"Shokado build directory with bin/ and std.sbc")
find_program(SHOKADO_BTO_C NAMES bto-c HINTS "${SHOKADO_DIR}/bin" NO_DEFAULT_PATH)
find_program(SHOKADO_LLC NAMES skd-llc HINTS "${SHOKADO_DIR}/bin" NO_DEFAULT_PATH)

# rush_shader_bento(<shader> [ENTRIES <name> ...] [BTO_OPTIONS <bto-c option> ...]
#                   [SPIRV_OPTIONS <skd-llc option> ...] [DEPENDS <dep> ...])
# Each entry point is written to <shader>.<entry>.metallib on Metal and <shader>.<entry>.bin otherwise.
function(rush_shader_bento shaderName)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "ENTRIES;BTO_OPTIONS;SPIRV_OPTIONS;DEPENDS")
	if(NOT SHOKADO_BTO_C OR NOT SHOKADO_LLC)
		message(FATAL_ERROR "bto-c or skd-llc was not found in ${SHOKADO_DIR}/bin. Set SHOKADO_DIR.")
	endif()
	if(NOT ARG_ENTRIES)
		set(ARG_ENTRIES main)
	endif()
	set(bytecode ${CMAKE_CFG_INTDIR}/${shaderName}.sbc)
	if(APPLE AND DEFINED RUSH_RENDER_API AND RUSH_RENDER_API STREQUAL "MTL")
		set(extension metallib)
		set(target --target=air --argument-buffers)
	else()
		set(extension bin)
		set(target --target=spirv --env=vulkan1.2 ${ARG_SPIRV_OPTIONS})
	endif()
	set(outputs)
	set(commands)
	foreach(entry IN LISTS ARG_ENTRIES)
		set(output ${CMAKE_CFG_INTDIR}/${shaderName}.${entry}.${extension})
		list(APPEND outputs ${output})
		list(APPEND commands COMMAND ${SHOKADO_LLC} ${target} --entry=${entry} ${bytecode} -o ${output})
	endforeach()
	add_custom_command(
		OUTPUT ${outputs}
		BYPRODUCTS ${bytecode}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CFG_INTDIR}
		COMMAND ${SHOKADO_BTO_C} --opt ${ARG_BTO_OPTIONS} -i ${SHOKADO_DIR} -o ${bytecode} ${CMAKE_CURRENT_SOURCE_DIR}/${shaderName}
		${commands}
		MAIN_DEPENDENCY ${CMAKE_CURRENT_SOURCE_DIR}/${shaderName}
		DEPENDS ${ARG_DEPENDS} ${SHOKADO_BTO_C} ${SHOKADO_LLC} ${SHOKADO_DIR}/std.sbc
	)
endfunction()
