# 3.21 is the oldest release tested (3.21.4 with GCC 16 and Clang 22): 3.20 cannot enable C17 for compilers that
# default to C23 ("does not know the compile flags"), and PROJECT_IS_TOP_LEVEL is new in 3.21.
cmake_minimum_required(VERSION 3.21)

project(sutekh
    VERSION 0.1.0
    DESCRIPTION "Sutekh M0 headless engine skeleton"
    LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Built when Sutekh is the top-level project; off when a consumer includes it with add_subdirectory, so the
# consumer's `all` and ctest list stay its own. A bench or example program that a test runs is also built whenever
# SUTEKH_BUILD_TESTS is on. Public libraries: Sutekh::* aliases (cmake/SutekhPublic.cmake).
option(SUTEKH_BUILD_TESTS "Build Sutekh's tests and register them with ctest" ${PROJECT_IS_TOP_LEVEL})
option(SUTEKH_BUILD_BENCH "Build Sutekh's bench programs (bench/)" ${PROJECT_IS_TOP_LEVEL})
option(SUTEKH_BUILD_EXAMPLES "Build Sutekh's example programs (examples/)" ${PROJECT_IS_TOP_LEVEL})

include(cmake/SutekhWarnings.cmake)
include(cmake/SutekhPlatform.cmake)
include(cmake/SutekhSanitizers.cmake)

# Frozen contract headers (single owner: M0-00). Consumed read-only.
set(SUTEKH_CONTRACT_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/include")

add_library(su_platform STATIC src/platform/su_platform.c)
target_include_directories(su_platform PUBLIC src/platform)
# su_thread.h (pthreads on POSIX, Win32 threads on Windows).
find_package(Threads REQUIRED)
target_link_libraries(su_platform PUBLIC Threads::Threads)
sutekh_apply_warnings(su_platform)

add_executable(sutekh src/platform/sutekh_main.c)
target_include_directories(sutekh PRIVATE "${SUTEKH_CONTRACT_INCLUDE}" src)
target_link_libraries(sutekh PRIVATE su_platform su_agent)
target_compile_definitions(sutekh PRIVATE
    SUTEKH_VERSION_STRING="${PROJECT_VERSION}"
    SUTEKH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
    SUTEKH_C_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    SUTEKH_C_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}")
sutekh_apply_warnings(sutekh)

if(SUTEKH_BUILD_TESTS)
    enable_testing()
endif()

add_library(su_world STATIC src/world/su_world.c)
target_include_directories(su_world PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
sutekh_apply_warnings(su_world)

if(SUTEKH_BUILD_TESTS)
add_executable(test_world tests/world/test_world.c)
target_link_libraries(test_world PRIVATE su_world)
sutekh_apply_warnings(test_world)
add_test(NAME world COMMAND test_world)
endif() # SUTEKH_BUILD_TESTS

# ---- BEGIN M2-00a generational entity table (su_ents; contract r2) ----
add_library(su_ents STATIC src/world/entities/su_ents.c)
target_include_directories(su_ents PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
sutekh_apply_warnings(su_ents)
if(SUTEKH_BUILD_TESTS)
add_executable(test_entities tests/entities/test_entities.c)
target_link_libraries(test_entities PRIVATE su_ents)
sutekh_apply_warnings(test_entities)
add_test(NAME entities COMMAND test_entities)
endif() # SUTEKH_BUILD_TESTS
# ---- END M2-00a generational entity table ----

if(SUTEKH_BUILD_TESTS)
# ---- BEGIN M3-08a exact accounting (test only; sources compiled with the counting seam) ----
add_library(su_world_acct_objs OBJECT src/world/su_world.c src/world/entities/su_ents.c
    src/world/entities/su_cmdq.c)
target_include_directories(su_world_acct_objs PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
sutekh_force_include(su_world_acct_objs "${CMAKE_CURRENT_SOURCE_DIR}/tests/world/acct_seam.h")
sutekh_apply_warnings(su_world_acct_objs)
add_executable(test_world_acct tests/world/test_world_acct.c $<TARGET_OBJECTS:su_world_acct_objs>)
target_include_directories(test_world_acct PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(test_world_acct PRIVATE su_ir)
sutekh_apply_warnings(test_world_acct)
add_test(NAME world_acct COMMAND test_world_acct)
endif() # SUTEKH_BUILD_TESTS
# ---- END M3-08a exact accounting ----

add_library(su_util STATIC src/ir/su_sha256.c src/ir/su_json.c)
target_include_directories(su_util PUBLIC "${SUTEKH_CONTRACT_INCLUDE}" PRIVATE src)
sutekh_apply_warnings(su_util)

add_library(su_ir STATIC src/ir/su_lir.c)
target_include_directories(su_ir PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_ir PUBLIC su_util)
sutekh_apply_warnings(su_ir)

if(SUTEKH_BUILD_TESTS)
add_executable(test_ir tests/ir/test_ir.c)
target_link_libraries(test_ir PRIVATE su_ir su_vm)
sutekh_apply_warnings(test_ir)
add_test(NAME ir COMMAND test_ir WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS

add_library(su_vm STATIC src/vm/su_vm.c src/vm/su_vm_plan.c)
target_include_directories(su_vm PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_vm PUBLIC su_world su_ir)
sutekh_apply_warnings(su_vm)

if(SUTEKH_BUILD_TESTS)
add_executable(test_vm tests/vm/test_vm.c)
target_link_libraries(test_vm PRIVATE su_vm)
sutekh_apply_warnings(test_vm)
add_test(NAME vm COMMAND test_vm WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# VM tiers (su_vm.h): planned against reference on hand-built edge cases and the racer capsule.
add_executable(test_vm_tiers tests/vm/test_vm_tiers.c)
target_link_libraries(test_vm_tiers PRIVATE su_vm)
sutekh_apply_warnings(test_vm_tiers)
add_test(NAME vm_tiers COMMAND test_vm_tiers WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS
if(UNIX)
    target_link_libraries(su_ir PUBLIC m) # sqrt: the estimate of src/ir/su_num_fast.h (su_vm, su_space3d)
endif()
if(SUTEKH_BUILD_TESTS)
# su_num_fast.h (planned VM tier) against the reference su_num.c, with and without compiler intrinsics.
add_executable(test_num_fast tests/num/test_num_fast.c)
target_link_libraries(test_num_fast PRIVATE su_vm)
sutekh_apply_warnings(test_num_fast)
add_test(NAME num_fast COMMAND test_num_fast 200000 1)
add_executable(test_num_fast_portable tests/num/test_num_fast.c)
target_compile_definitions(test_num_fast_portable PRIVATE SU_NUM_FAST_PORTABLE)
target_link_libraries(test_num_fast_portable PRIVATE su_vm)
sutekh_apply_warnings(test_num_fast_portable)
add_test(NAME num_fast_portable COMMAND test_num_fast_portable 100000 2)
endif() # SUTEKH_BUILD_TESTS
# numeric-3d stream (IR 0.3, fixed_q32_v1, space3d): every target lives in the included file.
include(cmake/SutekhNumeric3D.cmake)

file(GLOB SU_AGENT_SOURCES CONFIGURE_DEPENDS src/agent/*.c)
list(APPEND SU_AGENT_SOURCES src/runtime/worker.c src/runtime/registry.c src/runtime/schedule.c src/runtime/reload.c)
list(APPEND SU_AGENT_SOURCES src/runtime/rts/control_domains.c)
# ---- BEGIN M2-00c3 entity tick (src/runtime/entity_tick.c) ----
list(APPEND SU_AGENT_SOURCES src/runtime/entity_tick.c)
# ---- BEGIN M3-04a host entries (src/runtime/rts/host_decl.c) ----
list(APPEND SU_AGENT_SOURCES src/runtime/rts/host_decl.c src/runtime/rts/host_registry.c)
# ---- END M3-04a host entries ----
# ---- BEGIN M3-04 RTS host operators (profiles/rts/native) ----
list(APPEND SU_AGENT_SOURCES profiles/rts/native/rts_ops_common.c profiles/rts/native/rts_spatial.c profiles/rts/native/rts_scatter.c)
# ---- END M3-04 RTS host operators ----
# ---- END M2-00c3 entity tick ----
add_library(su_agent STATIC ${SU_AGENT_SOURCES})
target_include_directories(su_agent PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_agent PUBLIC su_vm su_world su_ir su_platform su_snapshot su_jobs su_cmdq su_migrate)
target_compile_definitions(su_agent PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(su_agent)

if(SUTEKH_BUILD_TESTS)
add_executable(worker_stub tests/control/worker_stub.c)
target_link_libraries(worker_stub PRIVATE su_agent)
target_compile_definitions(worker_stub PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(worker_stub)

add_executable(test_control tests/control/test_control.c)
target_link_libraries(test_control PRIVATE su_agent)
target_compile_definitions(test_control PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_control)
add_test(NAME control COMMAND test_control $<TARGET_FILE:worker_stub> WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS

add_library(su_snapshot STATIC src/world/snapshot.c src/runtime/checkpoint.c)
target_include_directories(su_snapshot PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_snapshot PUBLIC su_world su_ir su_platform)
sutekh_apply_warnings(su_snapshot)

if(SUTEKH_BUILD_TESTS)
add_executable(test_snapshot tests/snapshot/test_snapshot.c)
target_link_libraries(test_snapshot PRIVATE su_snapshot)
sutekh_apply_warnings(test_snapshot)
add_test(NAME snapshot COMMAND test_snapshot WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS

find_package(Threads REQUIRED)
add_library(su_jobs STATIC src/runtime/jobs/su_jobs.c src/runtime/jobs/su_effects.c)
target_include_directories(su_jobs PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_compile_definitions(su_jobs PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(su_jobs PUBLIC su_vm su_world su_ir su_platform Threads::Threads)
sutekh_apply_warnings(su_jobs)

if(SUTEKH_BUILD_TESTS)
add_executable(test_scheduler tests/scheduler/test_scheduler.c)
target_link_libraries(test_scheduler PRIVATE su_jobs)
target_compile_definitions(test_scheduler PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_scheduler)
add_test(NAME scheduler COMMAND test_scheduler WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# M1 closure B: the live tick loop with tick workers (schedule.c over su_jobs), compared with serial.
add_executable(test_tick_workers tests/scheduler/test_tick_workers.c)
target_link_libraries(test_tick_workers PRIVATE su_agent)
target_compile_definitions(test_tick_workers PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_tick_workers)
add_test(NAME tick_workers COMMAND test_tick_workers WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# M3-04a: host entries (T-HOST-01..10; test-only descriptors in tests/rts/host). T-HOST-07 needs the native build.
add_executable(test_host_entry tests/scheduler/test_host_entry.c tests/rts/host/host_test_ops.c)
target_link_libraries(test_host_entry PRIVATE su_agent)
target_include_directories(test_host_entry PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/host")
target_compile_definitions(test_host_entry PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_host_entry)
add_test(NAME host_entry COMMAND test_host_entry "${CMAKE_CURRENT_BINARY_DIR}/host_entry_scratch" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-04a T-HOST-11: restore and the world.create host branch against the real worker.c static functions.
add_executable(test_host_restore tests/rts/host/test_host_restore.c tests/rts/host/host_test_ops.c)
target_link_libraries(test_host_restore PRIVATE su_agent)
target_include_directories(test_host_restore PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/host")
target_compile_definitions(test_host_restore PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_host_restore)
add_test(NAME host_restore COMMAND test_host_restore "${CMAKE_CURRENT_BINARY_DIR}/host_restore_scratch" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-04: RTS host operators, known answers (10.1 SPATIAL, GATHER, SCATTER), store set, fault seams, records (T-HOST-05).
add_executable(test_rts_ops tests/rts/native/test_rts_ops.c)
target_link_libraries(test_rts_ops PRIVATE su_agent)
target_include_directories(test_rts_ops PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(test_rts_ops PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_rts_ops)
add_test(NAME rts_native_ops COMMAND test_rts_ops "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-04 T-HOST-05: production descriptors against the committed M3-04a records (see test_rts_records.c; the
# committed constants_hash check is a known blocker and fails until the owner resolves it).
add_executable(test_rts_records tests/rts/native/test_rts_records.c)
target_link_libraries(test_rts_records PRIVATE su_agent)
target_include_directories(test_rts_records PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(test_rts_records PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_rts_records)
add_test(NAME rts_native_records COMMAND test_rts_records "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-04: differential driver (C operators on scenes from bench/rts/gen against the bench/rts/ref model).
add_executable(test_rts_diff tests/rts/native/test_rts_diff.c)
target_link_libraries(test_rts_diff PRIVATE su_agent)
target_include_directories(test_rts_diff PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(test_rts_diff PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_rts_diff)
add_test(NAME rts_native_diff COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/native/diff_driver.py"
         --driver "$<TARGET_FILE:test_rts_diff>" --work "${CMAKE_CURRENT_BINARY_DIR}/rts_native_diff_scratch"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-04/M3-05 detectors for contract mutants M3-M20, M3-M30, M3-M35 (Python reference; M3-M18 and M3-M26 are skipped).
add_test(NAME rts_ref_m3_mutants COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/ref/m3_control_mutants.py")
# M3-05 replay recorder and replayer on the semantic model (T-RTS-REPLAY-1, -2 model side; -3 needs the engine).
add_test(NAME rts_replay COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/replay/test_replay.py")
# M3-05 T-RTS-LOAD-1 (a)-(c), (g) through a real supervisor with the full six-system RTS world.
add_test(NAME rts_load_engine COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/load/test_load_engine.py"
         $<TARGET_FILE:sutekh>)
# M3-05 T-RTS-CAPS-1 (config check at create) and T-RTS-CAPS-2 (kill-all tick) through a real supervisor.
add_test(NAME rts_caps_engine COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/load/test_caps_engine.py"
         $<TARGET_FILE:sutekh>)
# M3-05 T-RTS-REPLAY-1..3 with the engine backend of bench/rts/replay (record, replay, worker kill).
add_test(NAME rts_replay_engine COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/replay/test_replay_engine.py"
         $<TARGET_FILE:sutekh>)
# Q8 canonical snapshot/event comparison against the independent semantic model.
add_test(NAME rts_model_digest COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/replay/test_model_snapshot.py"
         --binary $<TARGET_FILE:sutekh> --max-rows 1024 --ticks 4)
set_tests_properties(rts_model_digest PROPERTIES TIMEOUT 120)
# M3-05 T-RTS-CTRL-1 on the 39-field RTS world through a real supervisor.
add_test(NAME rts_ctrl_engine COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/load/test_ctrl_engine.py"
         $<TARGET_FILE:sutekh>)

add_executable(test_reload tests/reload/test_reload.c)
target_link_libraries(test_reload PRIVATE su_agent)
target_compile_definitions(test_reload PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_reload)
add_test(NAME reload COMMAND test_reload $<TARGET_FILE:worker_stub> "${CMAKE_CURRENT_SOURCE_DIR}" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_snapshot_cp tests/snapshot_cp/test_snapshot_cp.c)
target_link_libraries(test_snapshot_cp PRIVATE su_agent)
target_compile_definitions(test_snapshot_cp PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_snapshot_cp)
add_test(NAME snapshot_cp COMMAND test_snapshot_cp $<TARGET_FILE:worker_stub> "${CMAKE_CURRENT_SOURCE_DIR}"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Regression: su_world_create_ext rejects a retired ID that is a live field when defaults is NULL.
add_executable(test_world_ext_retired tests/world/test_world_ext_retired.c)
target_link_libraries(test_world_ext_retired PRIVATE su_world su_ents)
sutekh_apply_warnings(test_world_ext_retired)
add_test(NAME world_ext_retired COMMAND test_world_ext_retired)

# Regression: su_world_restore_canonical rejects a NULL entity_ids array when row_count > 0.
add_executable(test_world_restore_null tests/world/test_world_restore_null.c)
target_link_libraries(test_world_restore_null PRIVATE su_world su_ents)
sutekh_apply_warnings(test_world_restore_null)
add_test(NAME world_restore_null COMMAND test_world_restore_null)

# Regression: su_lir_verify reports parser allocation failures instead of dereferencing NULL.
if(WIN32)
    # lld-link has no --wrap: the IR objects are compiled with an allocation seam instead.
    add_library(su_ir_oom_objs OBJECT src/ir/su_sha256.c src/ir/su_json.c src/ir/su_lir.c)
    target_include_directories(su_ir_oom_objs PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
    sutekh_force_include(su_ir_oom_objs "${CMAKE_CURRENT_SOURCE_DIR}/tests/ir/lir_oom_seam.h")
    add_executable(test_lir_oom tests/ir/test_lir_oom.c $<TARGET_OBJECTS:su_ir_oom_objs>)
    target_include_directories(test_lir_oom PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
    target_compile_definitions(test_lir_oom PRIVATE SU_LIR_OOM_SEAM)
else()
add_executable(test_lir_oom tests/ir/test_lir_oom.c)
target_link_libraries(test_lir_oom PRIVATE su_ir)
target_link_options(test_lir_oom PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc)
endif()
add_test(NAME lir_oom COMMAND test_lir_oom WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Regression: su_path_read_file must not block on a FIFO inside the project root.
if(WIN32)
    sutekh_unsupported_test(path_fifo "FIFO special files and alarm(2) do not exist on Windows")
else()
add_executable(test_path_fifo tests/agent/test_path_fifo.c src/agent/su_path.c)
target_include_directories(test_path_fifo PRIVATE include src)
target_link_libraries(test_path_fifo PRIVATE su_platform)
add_test(NAME path_fifo COMMAND test_path_fifo)
endif()
endif() # SUTEKH_BUILD_TESTS

# ---- BEGIN M1-01 optional native scalar backend (SUTEKH_NATIVE; default OFF) ----
# Enable with: cmake -DSUTEKH_NATIVE=ON -S . -B <build>   (the default build is unchanged)
option(SUTEKH_NATIVE "Build the M1 AsmJit native scalar backend and its tests" OFF)
if(SUTEKH_NATIVE)
    # The agent reports runtime_mode dev_native for this build (ARCHITECTURE section 7); see su_agent.c.
    target_compile_definitions(su_agent PRIVATE SUTEKH_NATIVE_BUILD=1)
    if(SUTEKH_BUILD_TESTS)
        target_compile_definitions(test_control PRIVATE SUTEKH_NATIVE_BUILD=1)
    endif()
    enable_language(CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)

    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit.lock.json" SU_ASMJIT_LOCK_TEXT)
    string(JSON SU_ASMJIT_COMMIT GET "${SU_ASMJIT_LOCK_TEXT}" commit)
    string(LENGTH "${SU_ASMJIT_COMMIT}" SU_ASMJIT_COMMIT_LEN)
    if(NOT SU_ASMJIT_COMMIT MATCHES "^[0-9a-f]+$" OR NOT SU_ASMJIT_COMMIT_LEN EQUAL 40)
        message(FATAL_ERROR "third_party/asmjit.lock.json has no pinned commit; run tools/bootstrap_asmjit.py")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit/asmjit/core/code_holder.cpp")
        message(FATAL_ERROR "AsmJit is not present; run: python3 tools/bootstrap_asmjit.py")
    endif()

    # Core and x86 translation units only (no ARM, A64, UJIT, and no *_test.cpp).
    file(GLOB SU_ASMJIT_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit/asmjit/core/*.cpp")
    file(GLOB SU_ASMJIT_X86_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit/asmjit/x86/*.cpp")
    # axl is AsmJit's support library (arena, vector, hash); core and x86 link against it.
    file(GLOB SU_ASMJIT_AXL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit/asmjit/axl/*.cpp")
    set(SU_ASMJIT_SOURCES ${SU_ASMJIT_CORE_SOURCES} ${SU_ASMJIT_X86_SOURCES} ${SU_ASMJIT_AXL_SOURCES})
    list(FILTER SU_ASMJIT_SOURCES EXCLUDE REGEX "/(arm|a64|ujit)[^/]*$|_test\\.cpp$|/arm/|/ujit/")

    add_library(su_asmjit STATIC ${SU_ASMJIT_SOURCES})
    # SYSTEM: warnings inside the pinned AsmJit headers (e.g. an unused variable in axl/commons.h under clang on
    # Windows) must not fail the -Werror build of our own translation units that include them.
    target_include_directories(su_asmjit SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asmjit")
    target_compile_definitions(su_asmjit PUBLIC ASMJIT_STATIC ASMJIT_NO_AARCH64 ASMJIT_NO_UJIT)
    # windows-2025-vs2026 (20261123.321.1) ships MSVC STL 14.52 (asserting Clang >= 22 via STL1000) alongside
    # LLVM Clang 20.1.8; allow compiling C++20 AsmJit/su_native units with Clang on Windows.
    target_compile_definitions(su_asmjit PUBLIC
        $<$<AND:$<PLATFORM_ID:Windows>,$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:Clang>>:_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH>)
    set_target_properties(su_asmjit PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_compile_options(su_asmjit PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-w>)

    # M1-03: AVX2 lowering (C++, same AsmJit library) and host capability detection (C).
    add_library(su_native STATIC backends/native/su_native.c backends/native/su_native_asmjit.cpp
                backends/native/avx2/su_native_avx2.cpp backends/native/avx2/su_native_caps.c
                # IR 0.3 scalar lowering and its C helpers (2026-10-18).
                backends/native/su_native_lower03.cpp backends/native/su_native_ops03.c)
    target_include_directories(su_native PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" src "${SUTEKH_CONTRACT_INCLUDE}")
    target_link_libraries(su_native PUBLIC su_ir su_vm su_asmjit) # su_vm: the plan builder (identity-row guard)
    target_compile_definitions(su_native PRIVATE SU_NATIVE_ASMJIT_COMMIT="${SU_ASMJIT_COMMIT}")
    set_target_properties(su_native PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    # Strict C17 set for the C files. The C++ adapter gets -Wall -Wextra (-Werror) only: the AsmJit
    # headers rely on compiler extensions that -pedantic rejects. -Werror follows SUTEKH_WERROR.
    set(su_native_werror "")
    if(SUTEKH_WERROR)
        set(su_native_werror -Werror)
    endif()
    target_compile_options(su_native PRIVATE
        $<$<AND:$<COMPILE_LANGUAGE:C>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Wall -Wextra ${su_native_werror} -pedantic>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Wall -Wextra ${su_native_werror}>)
    unset(su_native_werror)

    # M1-02b: the engine (supervisor and worker) gets the native artifact registry. The compile
    # definition SU_HAVE_NATIVE gates world.specialize; the default build does not define it.
    target_sources(su_agent PRIVATE src/runtime/native_versions.c)
    target_compile_definitions(su_agent PUBLIC SU_HAVE_NATIVE)
    target_link_libraries(su_agent PUBLIC su_native)

    if(SUTEKH_BUILD_TESTS)
    add_executable(test_native_scalar tests/native/scalar/test_native_scalar.c)
    target_link_libraries(test_native_scalar PRIVATE su_native su_vm su_world su_ir)
    sutekh_apply_warnings(test_native_scalar)

    set(SU_NATIVE_CORPUS_DIR "${CMAKE_CURRENT_BINARY_DIR}/native_scalar_corpus")
    add_test(NAME native_scalar_corpus_gen
             COMMAND ${SUTEKH_PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/scalar/gen/gen_corpus.py"
                     --out "${SU_NATIVE_CORPUS_DIR}"
                     --expect-sha "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/scalar/gen/corpus.sha256")
    add_test(NAME native_scalar COMMAND test_native_scalar "${SU_NATIVE_CORPUS_DIR}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(native_scalar PROPERTIES DEPENDS native_scalar_corpus_gen)

    # M1-03 AVX2 tests. The corpus is generated by the scalar generator with its own seed and
    # count; the digest is stored in tests/native/avx2/gen/corpus.sha256.
    add_executable(test_native_avx2 tests/native/avx2/test_native_avx2.c)
    target_link_libraries(test_native_avx2 PRIVATE su_native su_vm su_world su_ir)
    sutekh_apply_warnings(test_native_avx2)

    set(SU_NATIVE_AVX2_CORPUS_DIR "${CMAKE_CURRENT_BINARY_DIR}/native_avx2_corpus")
    add_test(NAME native_avx2_corpus_gen
             COMMAND ${SUTEKH_PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/scalar/gen/gen_corpus.py"
                     --out "${SU_NATIVE_AVX2_CORPUS_DIR}"
                     --seed 20261012 --count 5000
                     --expect-sha "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/avx2/gen/corpus.sha256")
    add_test(NAME native_avx2 COMMAND test_native_avx2 "${SU_NATIVE_AVX2_CORPUS_DIR}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(native_avx2 PROPERTIES DEPENDS native_avx2_corpus_gen)

    # M1-02b: artifact registry lifetime, admission and mapping hygiene (tests/native/qualification/).
    add_executable(test_native_versions tests/native/qualification/test_native_versions.c)
    target_link_libraries(test_native_versions PRIVATE su_agent su_native su_ir)
    sutekh_apply_warnings(test_native_versions)
    add_test(NAME native_versions COMMAND test_native_versions "${CMAKE_CURRENT_SOURCE_DIR}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    # M1-02c-1: world.specialize admission in a disposable worker (C07). The test worker is the production
    # worker entry compiled with SU_TEST_FAULT_HOOKS and the native registry; the seams exist only there.
    add_executable(native_test_worker tests/native/qualification/native_test_worker.c src/runtime/worker.c
                   src/runtime/native_versions.c)
    target_link_libraries(native_test_worker PRIVATE su_agent)
    target_compile_definitions(native_test_worker PRIVATE _POSIX_C_SOURCE=200809L SU_TEST_FAULT_HOOKS)
    sutekh_apply_warnings(native_test_worker)
    add_executable(test_specialize_admission tests/native/qualification/test_specialize_admission.c)
    target_link_libraries(test_specialize_admission PRIVATE su_agent su_native su_ir)
    sutekh_apply_warnings(test_specialize_admission)
    add_dependencies(test_specialize_admission native_test_worker)
    add_test(NAME specialize_admission COMMAND test_specialize_admission $<TARGET_FILE:native_test_worker>
             "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/specialize_admission_scratch"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # The production engine binary must carry none of the fault seams.
    # M1-02c-2: native kernel crash, quarantine and respecialization (test worker only).
    add_executable(test_native_fault tests/native/qualification/test_native_fault.c)
    target_link_libraries(test_native_fault PRIVATE su_agent su_native su_ir)
    sutekh_apply_warnings(test_native_fault)
    add_dependencies(test_native_fault native_test_worker)
    add_test(NAME native_fault COMMAND test_native_fault $<TARGET_FILE:native_test_worker>
             "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/native_fault_scratch"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # M1-02c-3: test supervisor = the agent library compiled with the test seams (SU_TEST_INTERLEAVE).
    # Only the test links it; sutekh is built from su_agent without SU_TEST_FAULT_HOOKS.
    add_library(su_agent_test STATIC ${SU_AGENT_SOURCES} src/runtime/native_versions.c)
    target_include_directories(su_agent_test PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
    target_link_libraries(su_agent_test PUBLIC su_vm su_world su_ir su_platform su_snapshot su_native su_jobs su_cmdq su_migrate)
    target_compile_definitions(su_agent_test PRIVATE _POSIX_C_SOURCE=200809L SU_HAVE_NATIVE SU_TEST_FAULT_HOOKS)
    sutekh_apply_warnings(su_agent_test)
    # M1 closure C: safe retirement (in-flight count, retirement inside a kernel call) and the quarantine
    # key. In process, against the agent library compiled with the test seams.
    add_executable(test_safe_retire tests/native/qualification/test_safe_retire.c)
    target_link_libraries(test_safe_retire PRIVATE su_agent_test su_native su_ir)
    target_compile_definitions(test_safe_retire PRIVATE _POSIX_C_SOURCE=200809L SU_HAVE_NATIVE)
    sutekh_apply_warnings(test_safe_retire)
    add_test(NAME safe_retire COMMAND test_safe_retire "${CMAKE_CURRENT_SOURCE_DIR}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # M1 closure C: chunked native kernels (N in {1,2,4} x {vm, scalar, avx2}, 100,001 and 1,000,000 rows,
    # chunk failure keeps the committed state). In process, against the agent library with the seams.
    add_executable(test_native_chunked tests/native/qualification/test_native_chunked.c)
    target_link_libraries(test_native_chunked PRIVATE su_agent_test su_native su_ir su_jobs)
    target_compile_definitions(test_native_chunked PRIVATE _POSIX_C_SOURCE=200809L SU_HAVE_NATIVE)
    sutekh_apply_warnings(test_native_chunked)
    add_test(NAME native_chunked COMMAND test_native_chunked "${CMAKE_CURRENT_SOURCE_DIR}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    add_executable(test_specialize_inflight tests/native/qualification/test_specialize_inflight.c)
    target_link_libraries(test_specialize_inflight PRIVATE su_agent_test su_native su_ir)
    sutekh_apply_warnings(test_specialize_inflight)
    add_dependencies(test_specialize_inflight native_test_worker)
    add_test(NAME specialize_inflight COMMAND test_specialize_inflight $<TARGET_FILE:native_test_worker>
             "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/specialize_inflight_scratch"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # M1-02c-3: 1000 specialize cycles and revision swaps on one agent (production supervisor).
    add_executable(test_specialize_churn tests/native/qualification/test_specialize_churn.c)
    target_link_libraries(test_specialize_churn PRIVATE su_agent su_native su_ir)
    sutekh_apply_warnings(test_specialize_churn)
    add_dependencies(test_specialize_churn native_test_worker)
    add_test(NAME specialize_churn COMMAND test_specialize_churn $<TARGET_FILE:native_test_worker>
             "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/specialize_churn_scratch"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # Under AddressSanitizer the allocator quarantine (256 MB by default) inflates RSS for reasons
    # unrelated to the engine, and the churn test's 16 MB RSS bound would fail. Cap the quarantine for
    # this test only; any ASAN_OPTIONS already set in the environment are kept. Non-sanitizer builds
    # ignore ASAN_OPTIONS.
    set(_su_churn_asan "quarantine_size_mb=1")
    if(DEFINED ENV{ASAN_OPTIONS} AND NOT "$ENV{ASAN_OPTIONS}" STREQUAL "")
        set(_su_churn_asan "$ENV{ASAN_OPTIONS}:${_su_churn_asan}")
    endif()
    set_tests_properties(specialize_churn PROPERTIES ENVIRONMENT "ASAN_OPTIONS=${_su_churn_asan}")
    add_test(NAME release_seams COMMAND ${SUTEKH_PYTHON}
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/qualification/check_release_seams.py"
             $<TARGET_FILE:sutekh>)
    endif() # SUTEKH_BUILD_TESTS
endif()
# ---- END M1-01 optional native scalar backend ----

if(SUTEKH_BUILD_TESTS)
# M1-02a: worker crash recovery tests (crash seam only in the test worker, never in sutekh)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/recovery_scratch")
add_executable(recovery_worker tests/recovery/recovery_worker.c src/runtime/worker.c)
target_link_libraries(recovery_worker PRIVATE su_agent)
target_compile_definitions(recovery_worker PRIVATE _POSIX_C_SOURCE=200809L SU_TEST_FAULT_HOOKS)
sutekh_apply_warnings(recovery_worker)
add_executable(test_recovery tests/recovery/test_recovery.c)
target_link_libraries(test_recovery PRIVATE su_agent)
target_compile_definitions(test_recovery PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_recovery)
add_test(NAME recovery COMMAND test_recovery $<TARGET_FILE:recovery_worker> "${CMAKE_CURRENT_SOURCE_DIR}"
         "${CMAKE_CURRENT_BINARY_DIR}/recovery_scratch" $<TARGET_FILE:sutekh>
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# M1 closure C: C07 containment observed from inside the child (rlimits, seccomp network denial,
# RLIMIT_FSIZE and RLIMIT_NOFILE). The probe method exists only in test workers (SU_TEST_FAULT_HOOKS).
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/containment_scratch")
if(WIN32)
    sutekh_unsupported_test(containment "rlimits, seccomp, Landlock, io_uring and /proc are Linux; see containment_win")
    # Windows counterpart: job object (process creation, commit limit), low integrity writes, crash reporting.
    add_executable(test_containment_win tests/recovery/test_containment_win.c)
    target_link_libraries(test_containment_win PRIVATE su_agent)
    sutekh_apply_warnings(test_containment_win)
    add_test(NAME containment_win COMMAND test_containment_win "${CMAKE_CURRENT_BINARY_DIR}/containment_scratch")
else()
add_executable(test_containment tests/recovery/test_containment.c)
target_link_libraries(test_containment PRIVATE su_agent)
target_compile_definitions(test_containment PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_containment)
add_dependencies(test_containment recovery_worker)
add_test(NAME containment COMMAND test_containment $<TARGET_FILE:recovery_worker>
         "${CMAKE_CURRENT_BINARY_DIR}/containment_scratch" "${CMAKE_CURRENT_SOURCE_DIR}"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# M1 closure D: digest field comparison and spool directory mode (unit checks, no worker).
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/hardening_scratch")
add_executable(test_hardening tests/recovery/test_hardening.c)
target_link_libraries(test_hardening PRIVATE su_agent)
target_compile_definitions(test_hardening PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_hardening)
add_test(NAME hardening COMMAND test_hardening "${CMAKE_CURRENT_BINARY_DIR}/hardening_scratch"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS

# M2-00b: bounded structural/event queues with canonical merge
add_library(su_cmdq STATIC src/world/entities/su_cmdq.c)
target_include_directories(su_cmdq PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_compile_definitions(su_cmdq PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(su_cmdq PUBLIC su_platform Threads::Threads)
sutekh_apply_warnings(su_cmdq)
if(SUTEKH_BUILD_TESTS)
add_executable(test_cmdq tests/entities/test_cmdq.c)
target_link_libraries(test_cmdq PRIVATE su_cmdq Threads::Threads)
target_compile_definitions(test_cmdq PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_cmdq)
add_test(NAME cmdq COMMAND test_cmdq WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Oversized dimensions must be refused without allocating or scanning cap arrays.
add_library(su_cmdq_admission_objs OBJECT src/world/entities/su_cmdq.c)
target_include_directories(su_cmdq_admission_objs PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
sutekh_force_include(su_cmdq_admission_objs "${CMAKE_CURRENT_SOURCE_DIR}/tests/entities/cmdq_admission_seam.h")
sutekh_apply_warnings(su_cmdq_admission_objs)
add_executable(test_cmdq_admission tests/entities/test_cmdq_admission.c
    $<TARGET_OBJECTS:su_cmdq_admission_objs>)
target_include_directories(test_cmdq_admission PRIVATE src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(test_cmdq_admission PRIVATE Threads::Threads)
sutekh_apply_warnings(test_cmdq_admission)
add_test(NAME cmdq_admission COMMAND test_cmdq_admission)
endif() # SUTEKH_BUILD_TESTS

# M3-05: control-plane domains (contract 2.2). Pure checks, no world state.
add_library(su_rts_control STATIC src/runtime/rts/control_domains.c)
target_include_directories(su_rts_control PUBLIC src include)
if(SUTEKH_BUILD_TESTS)
# M3-05 world.set_fields (contract 2.2): the worker handler against an RTS world built by world.create.
add_executable(test_world_set_fields tests/rts/control/test_world_set_fields.c)
target_link_libraries(test_world_set_fields PRIVATE su_agent)
target_include_directories(test_world_set_fields PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/host")
target_compile_definitions(test_world_set_fields PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_world_set_fields)
add_test(NAME rts_world_set_fields COMMAND test_world_set_fields "${CMAKE_CURRENT_BINARY_DIR}/rts_world_set_fields_scratch" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-05 world.spawn_batch and the RTS spawn rules (contract 2.2 D1, D3, OD-3b) against an RTS world.
add_executable(test_world_spawn_batch tests/rts/control/test_world_spawn_batch.c)
target_link_libraries(test_world_spawn_batch PRIVATE su_agent)
target_include_directories(test_world_spawn_batch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/host")
target_compile_definitions(test_world_spawn_batch PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_world_spawn_batch)
add_test(NAME rts_world_spawn_batch COMMAND test_world_spawn_batch "${CMAKE_CURRENT_BINARY_DIR}/rts_world_spawn_batch_scratch" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_control_domains tests/rts/control/test_control_domains.c)
target_link_libraries(test_control_domains PRIVATE su_rts_control)
add_test(NAME rts_control_domains COMMAND test_control_domains WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M3-05 (OD-20): per-system structural and event caps.
add_executable(test_cmdq_percap tests/entities/test_cmdq_percap.c)
target_link_libraries(test_cmdq_percap PRIVATE su_cmdq)
target_compile_definitions(test_cmdq_percap PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_cmdq_percap)
add_test(NAME cmdq_percap COMMAND test_cmdq_percap WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# T-RTS-CAPS-3: real six-system schedule at the old ceiling and the retained world limit.
add_executable(test_rts_capacity tests/entities/test_rts_capacity.c)
target_include_directories(test_rts_capacity PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/native")
target_link_libraries(test_rts_capacity PRIVATE su_agent)
sutekh_apply_warnings(test_rts_capacity)
add_test(NAME rts_capacity COMMAND test_rts_capacity WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(rts_capacity PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)

add_executable(test_rts_churn tests/entities/test_rts_churn.c)
target_include_directories(test_rts_churn PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/native")
target_link_libraries(test_rts_churn PRIVATE su_agent)
sutekh_apply_warnings(test_rts_churn)
add_test(NAME rts_churn COMMAND test_rts_churn)
set_tests_properties(rts_churn PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
endif() # SUTEKH_BUILD_TESTS

# ---- BEGIN M2-00c1 world integration (entity table in su_world; snapshot 0.2) ----
target_link_libraries(su_world PUBLIC su_ents su_ir)
if(SUTEKH_BUILD_TESTS)
add_executable(test_world_ents tests/entities/test_world_ents.c)
target_link_libraries(test_world_ents PRIVATE su_world)
sutekh_apply_warnings(test_world_ents)
add_test(NAME world_entities COMMAND test_world_ents WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# ---- END M2-00c1 world integration ----

# ---- BEGIN M2-00c3b world churn (100,000 spawn/despawn operations against a model) ----
add_executable(test_churn tests/entities/test_churn.c)
target_link_libraries(test_churn PRIVATE su_world)
sutekh_apply_warnings(test_churn)
add_test(NAME churn COMMAND test_churn WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# ---- END M2-00c3b world churn ----

# ---- BEGIN M2-00c3 entity tick integration (runtime/entity_tick.c over runtime/schedule.c) ----
add_executable(test_entity_tick tests/entities/test_entity_tick.c)
target_link_libraries(test_entity_tick PRIVATE su_agent su_world su_cmdq su_ents)
sutekh_apply_warnings(test_entity_tick)
add_test(NAME entity_tick COMMAND test_entity_tick WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS
# ---- END M2-00c3 entity tick integration ----

# ---- BEGIN M2-01a migration engine (schema migrations; contract M2_MIGRATION_CONTRACT.md) ----
add_library(su_migrate STATIC src/world/migration/su_migrate.c)
target_include_directories(su_migrate PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_migrate PUBLIC su_world su_vm su_ir su_ents su_snapshot)
sutekh_apply_warnings(su_migrate)
if(SUTEKH_BUILD_TESTS)
add_executable(test_migrate tests/migration/test_migrate.c)
target_link_libraries(test_migrate PRIVATE su_migrate)
sutekh_apply_warnings(test_migrate)
add_test(NAME migration_model COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/migration/model.py"
    --fixtures "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures" --out "${CMAKE_CURRENT_BINARY_DIR}/migration_expected.json")
add_test(NAME migration COMMAND test_migrate "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
    "${CMAKE_CURRENT_BINARY_DIR}/migration_expected.json" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(migration PROPERTIES DEPENDS migration_model)
# ---- END M2-01a migration engine ----

# ---- BEGIN M2-01b migration runtime (commit, rollback, recovery, crash stages; contract sections 3-6) ----
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/migration_runtime_scratch")
# The supervisor under test is built with the test seams (post-commit no-room); sutekh itself is not.
add_library(su_agent_hooks STATIC ${SU_AGENT_SOURCES})
target_include_directories(su_agent_hooks PUBLIC src "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_agent_hooks PUBLIC su_vm su_world su_ir su_platform su_snapshot su_jobs su_cmdq su_migrate)
target_compile_definitions(su_agent_hooks PRIVATE _POSIX_C_SOURCE=200809L SU_TEST_FAULT_HOOKS)
sutekh_apply_warnings(su_agent_hooks)
add_executable(test_migrate_runtime tests/migration-runtime/test_migrate_runtime.c)
target_link_libraries(test_migrate_runtime PRIVATE su_agent_hooks)
target_compile_definitions(test_migrate_runtime PRIVATE _POSIX_C_SOURCE=200809L)
sutekh_apply_warnings(test_migrate_runtime)
add_dependencies(test_migrate_runtime recovery_worker)
add_test(NAME migration_runtime COMMAND test_migrate_runtime $<TARGET_FILE:recovery_worker>
         "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/migration_runtime_scratch"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# M2-01 fixes2 (N2): every allocation of the migration engine goes through the counted wrappers.
add_test(NAME migration_alloc_points COMMAND ${SUTEKH_PYTHON} -I
         "${CMAKE_CURRENT_SOURCE_DIR}/tests/migration-runtime/check_alloc_points.py"
         "${CMAKE_CURRENT_SOURCE_DIR}/src/world/migration/su_migrate.c")
add_test(NAME migration_alloc_points_selftest COMMAND ${SUTEKH_PYTHON} -I
         "${CMAKE_CURRENT_SOURCE_DIR}/tests/migration-runtime/check_alloc_points.py" --self-test)
# ---- END M2-01b migration runtime ----

# Owner-amended T-RTS-LOAD-1(f): bounded large captures; supervisor recovery has separate broker evidence.
add_executable(test_rts_snapshot_limit tests/entities/test_rts_snapshot_limit.c)
target_include_directories(test_rts_snapshot_limit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/native")
target_link_libraries(test_rts_snapshot_limit PRIVATE su_agent)
sutekh_apply_warnings(test_rts_snapshot_limit)
add_test(NAME rts_snapshot_limit COMMAND test_rts_snapshot_limit)
set_tests_properties(rts_snapshot_limit PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)

# M3-06 real RPC edge slices and accepted-IR M3-M27 semantic mutant.
add_test(NAME rts_e2e_edges COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/e2e/edge_fixtures.py" --binary $<TARGET_FILE:sutekh>)
add_test(NAME rts_projectile_mutant COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/rts/e2e/projectile_mutant.py" --binary $<TARGET_FILE:sutekh>)
set_tests_properties(rts_e2e_edges rts_projectile_mutant PROPERTIES TIMEOUT 120)

# M3-07 independently authored hidden phase fixtures and full-schedule candidate installs.
foreach(behavior b3 b2 b1)
  add_test(NAME rts_${behavior}_hidden COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/bench/rts/agent_experiments/evaluate_${behavior}_hidden.py"
           --binary $<TARGET_FILE:sutekh> --out "${CMAKE_CURRENT_BINARY_DIR}/${behavior}-hidden-results.json")
  add_test(NAME rts_${behavior}_install COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/bench/rts/agent_experiments/install_${behavior}_live.py"
           --binary $<TARGET_FILE:sutekh> --out "${CMAKE_CURRENT_BINARY_DIR}/${behavior}-install-results.json")
  set_tests_properties(rts_${behavior}_hidden rts_${behavior}_install PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME rts_behavior_regeneration COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/bench/rts/agent_experiments/check_regeneration.py")
endif() # SUTEKH_BUILD_TESTS

# ---- BEGIN in-process host API (include/sutekh/host.h; planning/amendments/2026-10-18-downstream-host-work.md) ----
# The schedule, entity tick and host-operator declaration sources are compiled into the host library in their
# default configuration (no native tier, no test seams), so it does not pull in the control plane.
set(SU_HOST_SOURCES src/host/su_host.c src/host/su_host_clock.c src/host/su_replay.c src/host/su_xxh64.c src/runtime/schedule.c src/runtime/entity_tick.c src/runtime/rts/host_decl.c)
add_library(su_host STATIC ${SU_HOST_SOURCES})
target_include_directories(su_host PUBLIC "${SUTEKH_CONTRACT_INCLUDE}" PRIVATE src)
# The internal libraries are PRIVATE (linked, but their include directories and definitions do not reach users of
# su_host): the public usage requirement is include/ only.
target_link_libraries(su_host PRIVATE su_vm su_world su_ents su_ir su_jobs su_cmdq su_platform)
target_compile_definitions(su_host PRIVATE SUTEKH_VERSION_STRING="${PROJECT_VERSION}")
sutekh_apply_warnings(su_host)

add_library(su_nav2d STATIC profiles/nav2d/nav2d.c)
target_include_directories(su_nav2d PUBLIC "${SUTEKH_CONTRACT_INCLUDE}")
target_link_libraries(su_nav2d PUBLIC su_host)
sutekh_apply_warnings(su_nav2d)
if(SUTEKH_BUILD_TESTS)
    add_executable(test_nav2d tests/nav2d/test_nav2d.c)
    target_link_libraries(test_nav2d PRIVATE su_nav2d su_platform)
    target_include_directories(test_nav2d PRIVATE src)
    sutekh_apply_warnings(test_nav2d)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(test_nav2d PRIVATE SU_TEST_WRAP_ALLOC)
        target_link_options(test_nav2d PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc")
    endif()
    add_test(NAME nav2d COMMAND test_nav2d "${CMAKE_CURRENT_SOURCE_DIR}/profiles/nav2d/nav2d_flow.capsule.json")
endif()
# The same API as a shared library (sutekh_host.dll / libsutekh_host.so). Users define SUTEKH_HOST_DLL.
add_library(sutekh_host SHARED ${SU_HOST_SOURCES})
target_include_directories(sutekh_host PUBLIC "${SUTEKH_CONTRACT_INCLUDE}" PRIVATE src)
target_compile_definitions(sutekh_host PRIVATE SUTEKH_HOST_BUILD SUTEKH_VERSION_STRING="${PROJECT_VERSION}"
                           PUBLIC SUTEKH_HOST_DLL)
target_link_libraries(sutekh_host PRIVATE su_vm su_world su_ents su_ir su_jobs su_cmdq su_platform)
set_target_properties(sutekh_host PROPERTIES C_VISIBILITY_PRESET hidden)
set_target_properties(su_vm su_world su_ents su_util su_ir su_jobs su_cmdq su_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)
sutekh_apply_warnings(sutekh_host)
if(SUTEKH_BUILD_TESTS)
add_executable(test_host tests/host/test_host.c)
target_link_libraries(test_host PRIVATE su_host)
sutekh_apply_warnings(test_host)
add_test(NAME host_api COMMAND test_host WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# The same tests through the shared library (import library on Windows).
add_executable(test_host_dll tests/host/test_host.c)
target_link_libraries(test_host_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_host_dll)
add_test(NAME host_api_dll COMMAND test_host_dll WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# Host events, in-place restore and the fast digest (static: also the internal XXH64 vectors; DLL: public API only).
add_executable(test_host_tables tests/host/test_host_tables.c)
target_link_libraries(test_host_tables PRIVATE su_host)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Count allocations inside su_host_step (issue 140: a tick allocates nothing, also across tables).
    target_compile_definitions(test_host_tables PRIVATE SU_TEST_WRAP_ALLOC)
    target_link_options(test_host_tables PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc")
endif()
sutekh_apply_warnings(test_host_tables)
add_test(NAME host_tables COMMAND test_host_tables WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_host_tables_dll tests/host/test_host_tables.c)
target_link_libraries(test_host_tables_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_host_tables_dll)
add_test(NAME host_tables_dll COMMAND test_host_tables_dll WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Multi-table worlds, slice 2 (issue 140): the table-aware entity tick, operator events in a multi-table world,
# world slots, cross-table space3d, a stateful operator in a table other than 0, and the end-to-end two-kind world.
add_executable(test_host_tables_entities tests/host/test_host_tables_entities.c)
target_link_libraries(test_host_tables_entities PRIVATE su_host)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(test_host_tables_entities PRIVATE SU_TEST_WRAP_ALLOC)
    target_link_options(test_host_tables_entities PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc")
endif()
sutekh_apply_warnings(test_host_tables_entities)
add_test(NAME host_tables_entities COMMAND test_host_tables_entities
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_host_tables_entities_dll tests/host/test_host_tables_entities.c)
target_link_libraries(test_host_tables_entities_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_host_tables_entities_dll)
add_test(NAME host_tables_entities_dll COMMAND test_host_tables_entities_dll
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_host_rollback tests/host/test_host_rollback.c)
target_include_directories(test_host_rollback PRIVATE src)
target_link_libraries(test_host_rollback PRIVATE su_host)
sutekh_apply_warnings(test_host_rollback)
add_test(NAME host_rollback COMMAND test_host_rollback WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_host_rollback_dll tests/host/test_host_rollback.c)
target_link_libraries(test_host_rollback_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_host_rollback_dll)
add_test(NAME host_rollback_dll COMMAND test_host_rollback_dll WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# Fixed-step clock (include/sutekh/clock.h).
add_executable(test_clock tests/host/test_clock.c)
target_link_libraries(test_clock PRIVATE su_host)
sutekh_apply_warnings(test_clock)
add_test(NAME host_clock COMMAND test_clock)
# Command-stream replay (include/sutekh/replay.h): in-process checks, then a recording made by the static
# library in one process and verified through the DLL in another.
add_executable(test_replay tests/host/test_replay.c)
target_link_libraries(test_replay PRIVATE su_host)
sutekh_apply_warnings(test_replay)
add_test(NAME host_replay COMMAND test_replay WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
# A bounded run: the open-time layout checks once looped over the whole tick span of a hostile header.
set_tests_properties(host_replay PROPERTIES TIMEOUT 300)
add_executable(test_replay_dll tests/host/test_replay.c)
target_link_libraries(test_replay_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_replay_dll)
add_test(NAME host_replay_record COMMAND test_replay record "${CMAKE_CURRENT_BINARY_DIR}/host_replay.bin"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME host_replay_verify_dll COMMAND test_replay_dll verify "${CMAKE_CURRENT_BINARY_DIR}/host_replay.bin"
         WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(host_replay_verify_dll PROPERTIES DEPENDS host_replay_record)
# Issue 144: schedules of up to 64 systems and declared world schemas (static library and DLL), and the
# first-release API on worlds without a declared schema (pinned to the values before the change).
add_executable(test_host_schedule tests/host/test_host_schedule.c)
target_link_libraries(test_host_schedule PRIVATE su_host)
target_include_directories(test_host_schedule PRIVATE src)
target_compile_definitions(test_host_schedule PRIVATE SU_TEST_INTERNAL)
sutekh_apply_warnings(test_host_schedule)
add_test(NAME host_schedule COMMAND test_host_schedule WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_host_schedule_dll tests/host/test_host_schedule.c)
target_link_libraries(test_host_schedule_dll PRIVATE sutekh_host)
sutekh_apply_warnings(test_host_schedule_dll)
add_test(NAME host_schedule_dll COMMAND test_host_schedule_dll WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(test_host_compat tests/host/test_host_compat.c)
target_link_libraries(test_host_compat PRIVATE su_host)
sutekh_apply_warnings(test_host_compat)
add_test(NAME host_compat COMMAND test_host_compat WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS
# Example presentation-host loop (examples/host); run as a test so it keeps working.
if(SUTEKH_BUILD_EXAMPLES OR SUTEKH_BUILD_TESTS)
    add_executable(minimal_host examples/host/minimal_host.c)
    target_link_libraries(minimal_host PRIVATE sutekh_host)
    sutekh_apply_warnings(minimal_host)
endif()
if(SUTEKH_BUILD_TESTS)
    add_test(NAME example_minimal_host COMMAND minimal_host WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
# Observation bench (not a test): bench/host/bench_host.c, run by hand from the repository root.
if(SUTEKH_BUILD_BENCH)
    add_executable(bench_host bench/host/bench_host.c)
    target_include_directories(bench_host PRIVATE src)
    target_link_libraries(bench_host PRIVATE su_host)
    sutekh_apply_warnings(bench_host)
    add_executable(bench_host_tables bench/host/bench_host_tables.c)
    target_include_directories(bench_host_tables PRIVATE src)
    target_link_libraries(bench_host_tables PRIVATE su_host)
    sutekh_apply_warnings(bench_host_tables)
endif()
# ---- END in-process host API ----
include(cmake/SutekhHostOps.cmake)
include(cmake/SutekhDeterminism.cmake)
include(cmake/SutekhPresentation.cmake)
# ---- BEGIN UDP peer session & deterministic input/checksum sync (include/sutekh/net.h) ----
# Standalone host-side static library; su_agent and core VM never link to it (ENGINE_CONSTITUTION C07/C11).
add_library(su_net STATIC src/net/su_net.c)
target_include_directories(su_net PUBLIC "${SUTEKH_CONTRACT_INCLUDE}" PRIVATE src)
if(WIN32)
    target_link_libraries(su_net PRIVATE ws2_32)
else()
    target_compile_definitions(su_net PRIVATE _POSIX_C_SOURCE=200809L)
endif()
target_link_libraries(su_net PRIVATE su_host su_ir)
sutekh_apply_warnings(su_net)
if(NOT MSVC)
    target_compile_options(su_net PRIVATE -Wpadded)
endif()
if(SUTEKH_BUILD_TESTS)
    add_executable(test_net_protocol tests/net/test_net_protocol.c)
    target_link_libraries(test_net_protocol PRIVATE su_net)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT SUTEKH_ASAN_BUILD)
        target_compile_definitions(test_net_protocol PRIVATE SU_TEST_WRAP_ALLOC)
        target_link_options(test_net_protocol PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc")
    endif()
    sutekh_apply_warnings(test_net_protocol)
    add_test(NAME net_protocol COMMAND test_net_protocol)

    add_executable(test_net_peers tests/net/test_net_peers.c)
    target_link_libraries(test_net_peers PRIVATE su_net su_host)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT SUTEKH_ASAN_BUILD)
        target_compile_definitions(test_net_peers PRIVATE SU_TEST_WRAP_ALLOC)
        target_link_options(test_net_peers PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc")
    endif()
    sutekh_apply_warnings(test_net_peers)
    add_test(NAME net_peers COMMAND test_net_peers WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif() # SUTEKH_BUILD_TESTS
# ---- END UDP peer session ----
# ---- BEGIN app services (include/sutekh/app.h, http.h): storage, packaged files, device, pacing, HTTPS ----
# Host-side; su_agent and the core never link to it. On Android it needs SDL's activity in the same app at run time.
add_library(su_app STATIC src/app/su_app.c src/app/su_file.c src/app/su_jni.c src/app/su_http.c
    src/app/su_http_windows.c src/app/su_http_android.c)
target_include_directories(su_app PUBLIC "${SUTEKH_CONTRACT_INCLUDE}" PRIVATE src)
target_link_libraries(su_app PRIVATE su_platform su_util ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(su_app PRIVATE shell32 winhttp)
else()
    target_link_libraries(su_app PRIVATE m)
endif()
if(ANDROID)
    target_link_libraries(su_app PRIVATE android log)
endif()
sutekh_apply_warnings(su_app)
include(cmake/SutekhApp.cmake)
if(TARGET su_window AND TARGET su_render AND (SUTEKH_BUILD_EXAMPLES OR SUTEKH_BUILD_TESTS))
    sutekh_add_app(mobile_demo examples/mobile/mobile_demo.c)
    target_link_libraries(mobile_demo PRIVATE su_window su_render su_input su_audio su_host su_anim)
    if(NOT WIN32)
        target_link_libraries(mobile_demo PRIVATE m)
    endif()
    sutekh_apply_warnings(mobile_demo)
    set(sutekh_demo_args "")
    if(SUTEKH_HAVE_ASSET_IMPORT AND NOT CMAKE_CROSSCOMPILING)
        # its models, made and cooked here; the Android package takes the same files (--assets)
        set(sutekh_demo_assets "${CMAKE_CURRENT_BINARY_DIR}/mobile_demo_assets")
        set(sutekh_demo_source "${CMAKE_CURRENT_SOURCE_DIR}/examples/mobile/make_models.py")
        file(MAKE_DIRECTORY "${sutekh_demo_assets}")
        add_custom_command(OUTPUT "${sutekh_demo_assets}/hero.supak" "${sutekh_demo_assets}/imp.supak" "${sutekh_demo_assets}/arena.supak"
            COMMAND ${SUTEKH_PYTHON} -I "${sutekh_demo_source}" "${CMAKE_CURRENT_BINARY_DIR}/mobile_demo_models"
            COMMAND asset_cook cook mobile_demo_models/hero.glb "${sutekh_demo_assets}/hero.supak" --name hero --astc
            COMMAND asset_cook cook mobile_demo_models/imp.glb "${sutekh_demo_assets}/imp.supak" --name imp --astc
            COMMAND asset_cook cook mobile_demo_models/arena.glb "${sutekh_demo_assets}/arena.supak" --name arena --astc
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            DEPENDS "${sutekh_demo_source}" asset_cook VERBATIM)
        add_custom_target(mobile_demo_assets DEPENDS "${sutekh_demo_assets}/hero.supak")
        add_dependencies(mobile_demo mobile_demo_assets)
        target_compile_definitions(mobile_demo PRIVATE SU_DEMO_ASSETS="${sutekh_demo_assets}")
        set(sutekh_demo_args --models)
    endif()
    if(SUTEKH_BUILD_TESTS AND NOT ANDROID)
        # plays itself with scripted fingers; 77: no Vulkan device
        add_test(NAME demo_mobile COMMAND mobile_demo --offscreen "${CMAKE_CURRENT_BINARY_DIR}/mobile_demo.ppm" --frames 900
                 ${sutekh_demo_args})
        set_tests_properties(demo_mobile PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
if(SUTEKH_BUILD_TESTS)
    add_executable(test_app tests/app/test_app.c)
    target_include_directories(test_app PRIVATE src)
    target_link_libraries(test_app PRIVATE su_app su_platform)
    sutekh_apply_warnings(test_app)
    add_executable(test_http tests/app/test_http.c)
    target_include_directories(test_http PRIVATE src)
    target_link_libraries(test_http PRIVATE su_app su_platform su_util)
    sutekh_apply_warnings(test_http)
    if(NOT ANDROID) # there it needs a running app: examples/mobile
        add_test(NAME app COMMAND test_app)
        add_test(NAME app_http COMMAND ${SUTEKH_PYTHON} -I "${CMAKE_CURRENT_SOURCE_DIR}/tests/app/test_http.py"
                 $<TARGET_FILE:test_http>)
        set_tests_properties(app_http PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()
endif() # SUTEKH_BUILD_TESTS
# ---- END app services ----
include(cmake/SutekhPublic.cmake)
# Sanitizer builds only: the documented worker environment (cmake/SutekhSanitizers.cmake). Deferred so it runs
# after every test, including those registered by earlier deferred calls (cmake/SutekhNumeric3D.cmake).
cmake_language(DEFER CALL sutekh_sanitizer_test_environment)
