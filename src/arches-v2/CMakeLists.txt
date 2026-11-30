set(ARCHES_SOURCES
  "main.cpp"
  "isa/registers.cpp"
  "isa/riscv.cpp"
  "simulator/simulator.cpp"
  "units/trax/unit-rt-core.cpp"
  "units/unit-cache.cpp"
  "units/unit-cache-base.cpp"
  "units/unit-dram.cpp"
  "units/unit-stream-cache.cpp"
  "units/unit-texture.cpp"
  "units/unit-tp.cpp"
  "util/elf.cpp"
  "util/file.cpp"
  "util/stbi.cpp"
  "util/string.cpp"
  "bc1.cpp"
)

file(GLOB_RECURSE ARCHES_HEADERS CONFIGURE_DEPENDS "*.hpp" "*.h")
file(GLOB ARCHES_RAMULATOR_CONFIG_FILES CONFIGURE_DEPENDS "units/ramulator/config-files/*.yaml")

add_executable(arches
  ${ARCHES_SOURCES}
  ${ARCHES_HEADERS}
  ${ARCHES_RAMULATOR_CONFIG_FILES}
)

set_target_properties(arches PROPERTIES
  OUTPUT_NAME "arches"
  FOLDER "Applications"
  VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:arches>"
  VS_DEBUGGER_COMMAND_ARGUMENTS "--scene-name=cornell-box --framebuffer-width=16 --framebuffer-height=16"
)

arches_set_output_dirs(arches)

target_compile_features(arches PRIVATE cxx_std_20)

file(TO_CMAKE_PATH "${ARCHES_DATASET_DIR}" ARCHES_DEFAULT_DATASET_DIR_CMAKE)
file(TO_CMAKE_PATH "${ARCHES_RAMULATOR_CONFIG_DIR}" ARCHES_RAMULATOR_CONFIG_DIR_CMAKE)
file(TO_CMAKE_PATH "${ARCHES_DEFAULT_KERNEL_PATH}" ARCHES_DEFAULT_KERNEL_PATH_CMAKE)

target_compile_definitions(arches
  PRIVATE
    UNICODE
    _UNICODE
    ARCHES_DEFAULT_DATASET_DIR="${ARCHES_DEFAULT_DATASET_DIR_CMAKE}"
    ARCHES_DEFAULT_CONFIG_DIR="${ARCHES_RAMULATOR_CONFIG_DIR_CMAKE}"
    ARCHES_DEFAULT_KERNEL_PATH="${ARCHES_DEFAULT_KERNEL_PATH_CMAKE}"
)

target_compile_options(arches
  PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/bigobj>
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>
)

target_include_directories(arches
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/external"
)

# stdc++fs: std::filesystem lives in a separate library on GCC < 9.
target_link_libraries(arches
  PRIVATE
    TBB::tbb
    Threads::Threads
    arches::ramulator
    $<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_LESS:$<CXX_COMPILER_VERSION>,9.0>>:stdc++fs>
)

arches_stage_runtime_assets(arches)
arches_copy_runtime_dlls(arches)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${ARCHES_SOURCES} ${ARCHES_HEADERS} ${ARCHES_RAMULATOR_CONFIG_FILES})

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/framebuffer-completion.cpp")
  add_executable(framebuffer-completion-test
    "tests/framebuffer-completion.cpp"
    "simulator/simulator.cpp"
    "units/unit-tp.cpp"
    "units/unit-cache.cpp"
    "units/unit-cache-base.cpp"
    "units/unit-texture.cpp"
    "isa/registers.cpp"
    "isa/riscv.cpp"
    "bc1.cpp"
    "util/stbi.cpp"
  )
  target_include_directories(framebuffer-completion-test PRIVATE $<TARGET_PROPERTY:arches,INCLUDE_DIRECTORIES>)
  target_link_libraries(framebuffer-completion-test PRIVATE TBB::tbb Threads::Threads)
  target_compile_options(framebuffer-completion-test PRIVATE
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>)
  arches_set_output_dirs(framebuffer-completion-test)
  arches_copy_runtime_dlls(framebuffer-completion-test)
  add_test(NAME framebuffer-completion COMMAND framebuffer-completion-test)
endif()

if(BUILD_TESTING)
  add_executable(texture-traffic-test
    "tests/texture-traffic.cpp" "units/unit-cache.cpp" "units/unit-cache-base.cpp"
    "units/unit-stream-cache.cpp" "units/unit-dram.cpp" "simulator/simulator.cpp")
  target_include_directories(texture-traffic-test PRIVATE $<TARGET_PROPERTY:arches,INCLUDE_DIRECTORIES>)
  target_compile_definitions(texture-traffic-test PRIVATE $<TARGET_PROPERTY:arches,COMPILE_DEFINITIONS>)
  target_link_libraries(texture-traffic-test PRIVATE TBB::tbb Threads::Threads arches::ramulator)
  target_compile_options(texture-traffic-test PRIVATE
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>)
  arches_set_output_dirs(texture-traffic-test)
  arches_copy_runtime_dlls(texture-traffic-test)
  add_test(NAME texture-traffic COMMAND texture-traffic-test)
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/texture-correctness.cpp")
  add_executable(texture-correctness-test
    "tests/texture-correctness.cpp"
    "simulator/simulator.cpp"
    "units/unit-texture.cpp"
    "bc1.cpp"
    "util/stbi.cpp"
  )
  target_include_directories(texture-correctness-test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/external")
  target_link_libraries(texture-correctness-test PRIVATE TBB::tbb Threads::Threads
    $<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_LESS:$<CXX_COMPILER_VERSION>,9.0>>:stdc++fs>)
  target_compile_options(texture-correctness-test PRIVATE
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>)
  arches_set_output_dirs(texture-correctness-test)
  arches_copy_runtime_dlls(texture-correctness-test)
  add_test(NAME texture-correctness COMMAND texture-correctness-test)
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/bc1-decoder-timing.cpp")
  add_executable(bc1-decoder-timing-test
    "tests/bc1-decoder-timing.cpp"
    "units/unit-texture.cpp"
    "bc1.cpp"
    "util/stbi.cpp"
  )
  target_include_directories(bc1-decoder-timing-test PRIVATE $<TARGET_PROPERTY:arches,INCLUDE_DIRECTORIES>)
  target_link_libraries(bc1-decoder-timing-test PRIVATE TBB::tbb Threads::Threads)
  target_compile_options(bc1-decoder-timing-test PRIVATE
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>)
  arches_set_output_dirs(bc1-decoder-timing-test)
  arches_copy_runtime_dlls(bc1-decoder-timing-test)
  add_test(NAME bc1-decoder-timing COMMAND bc1-decoder-timing-test)
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/texture-instrumentation.cpp")
  add_executable(texture-instrumentation-test
    "tests/texture-instrumentation.cpp" "units/unit-texture.cpp" "bc1.cpp" "util/stbi.cpp")
  target_include_directories(texture-instrumentation-test PRIVATE $<TARGET_PROPERTY:arches,INCLUDE_DIRECTORIES>)
  target_compile_definitions(texture-instrumentation-test PRIVATE $<TARGET_PROPERTY:arches,COMPILE_DEFINITIONS>)
  target_link_libraries(texture-instrumentation-test PRIVATE TBB::tbb Threads::Threads arches::ramulator)
  target_compile_options(texture-instrumentation-test PRIVATE
    $<$<AND:$<PLATFORM_ID:Linux>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-march=native>)
  arches_set_output_dirs(texture-instrumentation-test)
  arches_copy_runtime_dlls(texture-instrumentation-test)
  add_test(NAME texture-instrumentation COMMAND texture-instrumentation-test)
endif()
