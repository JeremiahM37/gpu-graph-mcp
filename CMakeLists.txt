cmake_minimum_required(VERSION 3.16)

project(gpu_graph_mcp
    VERSION 0.1.0
    DESCRIPTION "Knowledge-graph MCP server for GPU/accelerator state"
    LANGUAGES C)

# ---- Standard & defaults ---------------------------------------------------
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)  # we use getline(3) (POSIX) via _GNU_SOURCE below

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Build type" FORCE)
endif()

# ---- Options ---------------------------------------------------------------
option(GPU_GRAPH_STATIC "Link the binary fully statically (needs static libc)" OFF)
option(GPU_GRAPH_ASAN "Build with AddressSanitizer + UBSan" OFF)
option(GPU_GRAPH_WERROR "Treat warnings as errors" OFF)
option(GPU_GRAPH_BUILD_TESTS "Build the test suite" ON)

# ---- Warnings --------------------------------------------------------------
set(GPU_GRAPH_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    -Wno-sign-conversion)
if(GPU_GRAPH_WERROR)
    list(APPEND GPU_GRAPH_WARNINGS -Werror)
endif()

# ---- Core library ----------------------------------------------------------
add_library(gpugraph_core STATIC
    src/json.c
    src/log.c
    src/graph.c
    src/procinfo.c
    src/backend.c
    src/nvml_loader.c
    src/nvml_backend.c
    src/smi_backend.c
    src/amd_backend.c
    src/query.c
    src/tools.c
    src/mcp.c)
target_include_directories(gpugraph_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nvml)
target_compile_definitions(gpugraph_core PUBLIC
    _GNU_SOURCE
    # Single-source the server version from project(... VERSION) above.
    MCP_SERVER_VERSION="${PROJECT_VERSION}")
target_compile_options(gpugraph_core PRIVATE ${GPU_GRAPH_WARNINGS})
# libm for floor/fabs/isnan in the JSON number serializer.
find_library(MATH_LIBRARY m)
if(MATH_LIBRARY)
    target_link_libraries(gpugraph_core PUBLIC ${MATH_LIBRARY})
endif()
# libdl for dlopen-ing NVML at runtime (empty on macOS).
target_link_libraries(gpugraph_core PUBLIC ${CMAKE_DL_LIBS})

if(GPU_GRAPH_ASAN)
    target_compile_options(gpugraph_core PUBLIC
        -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(gpugraph_core PUBLIC -fsanitize=address,undefined)
endif()

# ---- Executable ------------------------------------------------------------
add_executable(gpu-graph-mcp src/main.c)
target_link_libraries(gpu-graph-mcp PRIVATE gpugraph_core)
target_compile_options(gpu-graph-mcp PRIVATE ${GPU_GRAPH_WARNINGS})

if(GPU_GRAPH_STATIC)
    target_link_options(gpu-graph-mcp PRIVATE -static)
endif()

install(TARGETS gpu-graph-mcp RUNTIME DESTINATION bin)

# ---- Tests -----------------------------------------------------------------
if(GPU_GRAPH_BUILD_TESTS)
    enable_testing()

    # Each unit test links the core library and runs as a ctest case.
    foreach(t json graph procinfo nvml_backend smi query edge)
        add_executable(test_${t} tests/test_${t}.c)
        target_link_libraries(test_${t} PRIVATE gpugraph_core)
        target_compile_options(test_${t} PRIVATE ${GPU_GRAPH_WARNINGS})
        add_test(NAME ${t} COMMAND test_${t})
    endforeach()

    # The AMD test runs against a captured sysfs snapshot (no GPU needed).
    add_executable(test_amd tests/test_amd.c)
    target_link_libraries(test_amd PRIVATE gpugraph_core)
    target_compile_options(test_amd PRIVATE ${GPU_GRAPH_WARNINGS})
    target_compile_definitions(test_amd PRIVATE
        AMD_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/amd-strix-halo/sys")
    add_test(NAME amd COMMAND test_amd)

    # Black-box protocol test driven by a shell script + the real binary.
    find_program(BASH_PROGRAM bash)
    if(BASH_PROGRAM)
        add_test(NAME protocol
            COMMAND ${BASH_PROGRAM} ${CMAKE_CURRENT_SOURCE_DIR}/tests/protocol_test.sh
                    $<TARGET_FILE:gpu-graph-mcp>)
    endif()
endif()
