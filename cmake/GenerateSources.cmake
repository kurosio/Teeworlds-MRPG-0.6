set(generated_dir "${PROJECT_BINARY_DIR}/src/generated")
file(MAKE_DIRECTORY "${generated_dir}")

# A generator can run without changing its output. Preserve timestamps for PCH consumers.
function(mrpg_generate filename script)
  cmake_parse_arguments(GEN "" "" "ARGS;DEPENDS" ${ARGN})
  set(output "${generated_dir}/${filename}")
  add_custom_command(
    OUTPUT "${output}"
    COMMAND "${Python3_EXECUTABLE}" "${script}" ${GEN_ARGS} > "${output}.tmp"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${output}.tmp" "${output}"
    COMMAND "${CMAKE_COMMAND}" -E remove -f "${output}.tmp"
    DEPENDS "${script}" ${GEN_DEPENDS}
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    VERBATIM
  )
endfunction()

function(mrpg_generate_data filename mode)
  mrpg_generate("${filename}" datasrc/compile.py ARGS "${mode}"
    DEPENDS datasrc/content.py datasrc/datatypes.py datasrc/network.py datasrc/sound_manifest.py ${ARGN})
endfunction()

mrpg_generate_data(protocol.h network_header)
mrpg_generate_data(protocol.cpp network_source)
add_custom_target(generated-protocol DEPENDS "${generated_dir}/protocol.h")

set(hash_inputs
  src/engine/shared/protocol.h
  src/game/tuning.h
  src/game/gamecore.cpp
  "${generated_dir}/protocol.h"
)
mrpg_generate(nethash.cpp scripts/cmd5.py ARGS ${hash_inputs} DEPENDS ${hash_inputs})

set(revision_dependencies)
if(GIT_FOUND)
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --absolute-git-dir
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    OUTPUT_VARIABLE git_dir OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  foreach(ref HEAD logs/HEAD)
    if(git_dir AND EXISTS "${git_dir}/${ref}")
      list(APPEND revision_dependencies "${git_dir}/${ref}")
    endif()
  endforeach()
endif()
mrpg_generate(git_revision.cpp scripts/git_revision.py DEPENDS ${revision_dependencies})

if(SERVER_COMPILE)
  file(GLOB_RECURSE sound_files CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/server_data/sounds/*.opus")
  mrpg_generate_data(data_types.h content_types_header)
  mrpg_generate_data(server_data.cpp server_content_source)
  mrpg_generate_data(server_data.h server_content_header server_data/sounds/sound.manifest ${sound_files})
  add_custom_target(generated-server-data DEPENDS "${generated_dir}/data_types.h" "${generated_dir}/server_data.h")
endif()
