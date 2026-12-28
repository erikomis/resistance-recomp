# The Android native build: libSDL2.so and libmain.so (EBOOT) or libgame.so
# (game.self, -DRES_ANDROID_LIB=game) for arm64-v8a. From the PES 2013 port.
# EXPERIMENTAL. Configured and built by android/build.sh, not by hand.
#
#   -DPS3RECOMP_DIR=<toolkit>        the patched toolkit (tools/setup_toolkit.sh)
#   -DRECOMP_DIR=<lift>              recompiled/BCUS98107 (EBOOT) or .../game_module_v17 (game.self)
#   -DSPU_DIR=<port/spu or port/spu_v17>   the lifted SPU images
#   -DRES_SDL2_SOURCE=<SDL2 source>  SDL 2.32 release tree
#   -DRES_GLSLANG_SOURCE=<glslang>   glslang 15 release tree
cmake_minimum_required(VERSION 3.20)
project(ResistanceAndroid C CXX)
# Everything ends up inside shared objects.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT ANDROID OR NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" AND NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "android/ is the arm64-v8a build: use the NDK toolchain with ANDROID_ABI=arm64-v8a")
endif()

foreach(v RES_SDL2_SOURCE RES_GLSLANG_SOURCE)
    if(NOT EXISTS "${${v}}/CMakeLists.txt")
        message(FATAL_ERROR "${v} does not point at a source tree (${${v}})")
    endif()
endforeach()

# SDL2 as the shared library SDLActivity loads (it calls into Java by name, so
# it is libSDL2.so, not linked into libmain.so).
set(SDL_SHARED ON  CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST   OFF CACHE BOOL "" FORCE)
add_subdirectory("${RES_SDL2_SOURCE}" sdl2)

# glslang, static, for HLSL -> SPIR-V on the device (rsx_shader_spirv.cpp),
# with SPIRV-Tools: glslang's HLSL front end leaves the legalization passes
# to the optimizer, and without them every program reached the driver with
# the decompiler's float4 r[64]/h[64] as function arrays and its init loops.
# Adreno's compiler (libllvm-qgl) crashed in vkCreateGraphicsPipelines on the
# larger ones. glslang's own pass list does not remove them (no loop
# unrolling), so rsx_shader_spirv.cpp runs SPIRV-Tools' legalization and
# performance passes after it.
# SPIRV-Tools and SPIRV-Headers go in External/ at the commits glslang's
# known_good.json names. No binaries, no tests, no install.
if(NOT IS_DIRECTORY "${RES_GLSLANG_SOURCE}/External/spirv-tools/external/spirv-headers/include")
    message(FATAL_ERROR "glslang needs SPIRV-Tools in External/spirv-tools and SPIRV-Headers in "
                        "External/spirv-tools/external/spirv-headers (commits in known_good.json)")
endif()
set(BUILD_SHARED_LIBS         OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT                ON  CACHE BOOL "" FORCE)
set(ENABLE_HLSL               ON  CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES   OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER        OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS             OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL    OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL            ON  CACHE BOOL "" FORCE)
set(SPIRV_SKIP_EXECUTABLES    ON  CACHE BOOL "" FORCE)
set(SPIRV_SKIP_TESTS          ON  CACHE BOOL "" FORCE)
set(SPIRV_WERROR              OFF CACHE BOOL "" FORCE)
set(SKIP_SPIRV_TOOLS_INSTALL  ON  CACHE BOOL "" FORCE)
add_subdirectory("${RES_GLSLANG_SOURCE}" glslang EXCLUDE_FROM_ALL)
# The runtime is built at -O2 by the toolkit; glslang only runs on new shaders.
foreach(t glslang SPIRV glslang-default-resource-limits SPIRV-Tools-static SPIRV-Tools-opt)
    if(TARGET ${t})
        set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON)
        target_compile_options(${t} PRIVATE -O2 -w)
    endif()
endforeach()

# An installed glslang has <glslang/SPIRV/...>; its source tree has SPIRV/ at
# the top. A shim directory gives the installed spelling.
set(_glslang_shim "${CMAKE_BINARY_DIR}/glslang_shim")
file(MAKE_DIRECTORY "${_glslang_shim}/glslang")
file(CREATE_LINK "${RES_GLSLANG_SOURCE}/SPIRV" "${_glslang_shim}/glslang/SPIRV" SYMBOLIC)
target_include_directories(SPIRV INTERFACE "$<BUILD_INTERFACE:${_glslang_shim}>")

# The Vulkan RSX backend is the Android renderer; the toolkit's libraries are
# linked into a shared object, so everything is position independent.
set(PS3RECOMP_RSX_VULKAN ON CACHE BOOL "" FORCE)

# PPU hot paths for this build only (ppu_tls.h, the lifted ppu_recomp.h):
# PPU_TRAMP_IN_CTX keeps the lifted code's pending branch in the context
# instead of a __thread variable, which costs a tlsdesc_resolver_dynamic call
# per access in a dlopen'ed library; PPU_INLINE_STORES inlines the guest
# store fast path. -DRES_PPU_FASTPATHS=OFF builds without both.
option(RES_PPU_FASTPATHS "PPU trampoline in the context + inline guest stores" ON)
if(RES_PPU_FASTPATHS)
    add_compile_definitions(PPU_TRAMP_IN_CTX=1 PPU_INLINE_STORES=1)
endif()
# RES_PPU_MEM_GATE (opt-in): the inline guest loads and stores test one byte of
# a 64 KiB-page table (ppu_mem_gate_rd / ppu_mem_gate_wr, filled by the runtime
# from the same flags) instead of re-reading up to seven globals per access:
# ~6 host instructions per load instead of 22, ~11 per store instead of 30
# (ppu_recomp.h, runtime/ppu/ppu_loader.cpp ppu_mem_gate_refresh). Needs
# RES_PPU_FASTPATHS. PPU_MEM_GATE=0 in the environment sends every access out
# of line (diagnostic only, slower than a build without the option).
option(RES_PPU_MEM_GATE "Lifted PPU loads/stores gated by one page-table byte" OFF)
if(RES_PPU_MEM_GATE)
    add_compile_definitions(PPU_MEM_GATE=1)
endif()
# The lifted PPU code itself (port/CMakeLists.txt):
# RES_PPU_REG_LOCALS keeps guest registers in C locals between calls
# (tools/ppu_reg_locals.py, from the inFAMOUS 2 port); RES_PPU_DSO_LOCAL
# addresses the runtime globals the inline accessors read without the GOT
# (port/ppu_dso_local.h) and links with -Bsymbolic.
option(RES_PPU_REG_LOCALS "Lifted PPU registers as C locals" OFF)
option(RES_PPU_DSO_LOCAL "Lifted PPU code reads runtime globals PC-relative" OFF)
# RES_PPU_MUSTTAIL: guest tail calls as [[clang::musttail]] instead of the
# trampoline slot + drain (tools/ppu_musttail.py).
option(RES_PPU_MUSTTAIL "Lifted PPU tail calls as musttail" OFF)
# RES_SPU_COUNTDOWN: lifted SPU countdown delay loops run natively and wait in
# WFE for the reserved line instead of spinning (tools/spu_countdown.py).
option(RES_SPU_COUNTDOWN "Lifted SPU delay loops wait instead of spinning" ON)
# RES_SPU_FP_NATIVE_ALWAYS: lifted SPU float ops without the run-time
# SPU_FP_NATIVE test; RES_SPU_PROMOTE_REGS: SPU registers as C locals
# (tools/spu_promote_regs.py).
option(RES_SPU_FP_NATIVE_ALWAYS "Lifted SPU float ops always native" ON)
option(RES_SPU_PROMOTE_REGS "Lifted SPU registers as C locals" ON)
# RES_SPU_PROMOTE_SELECT: promote only loops without calls and register-dense functions.
option(RES_SPU_PROMOTE_SELECT "SPU register promotion only where it pays" ON)
# Images left as lifted: the raw SPU programs (channel/MMIO-bound, the 12/24 hang study)
# and the captured image.
set(RES_SPU_PROMOTE_EXCLUDE "rawspu|captured" CACHE STRING "Regex of SPU images kept without register promotion")
# RES_SPU_FP_HOIST (with RES_SPU_FP_RELAXED): one FPCR mode check per function entry, label
# and call instead of one per float op (tools/spu_fp_hoist.py; 97b8 0x12940 loop 470 -> 304).
option(RES_SPU_FP_HOIST "Relaxed SPU float ops without the per-op FPCR check" ON)
# RES_SPU_FP_RELAXED: lifted SPU float add/mul/fma as bare NEON ops (RZ + flush-to-zero),
# without the SPU extended range: 50-70% less code in float-heavy jobs.
option(RES_SPU_FP_RELAXED "Lifted SPU float ops relaxed (approximate xfloat)" ON)
# Kept exact: images that put SPU extended-range constants (exponent 255) into float
# math, which NEON reads as NaN: 3be5 (0x7FFFFFFE) and dff22 (0x7FFFF2CA in an fa
# feeding an fcgt, so the relaxed path takes the other branch).
set(RES_SPU_FP_RELAXED_EXCLUDE "3be5f75fbc4c|dff22d916d59" CACHE STRING "Regex of SPU images kept on the exact float path")
# RES_SPU_FP_RELAXED_GUARD: images that take the relaxed path with lane checks instead
# (operand exponent 255 or a result at FLT_MAX redone exactly): bit-identical to the exact
# path on 2M random-bit lanes, ~6 instructions per op instead of ~20. Wins over the
# exclusions above. Empty = off. On by default for the two exact images (12/24-26 tablet runs).
set(RES_SPU_FP_RELAXED_GUARD "3be5f75fbc4c|dff22d916d59" CACHE STRING "Regex of SPU images on the guarded relaxed float path")
# RES_SPU_NEON_LEAN (opt-in): leaner NEON forms of three SPU helper families in
# the lifted SPU code, bit-identical to the reference loops
# (runtime/spu/tests/test_spu_neon_lean.c): shufb in host byte order (7 vector
# instructions instead of 13; ~14% of the operations of the hot job functions),
# fceq/fcgt/fcmeq/fcmgt as int32 keys (16 instead of ~46), cbd/chd/cdd and
# cbx/chx/cwx/cdx as a vector select instead of byte stores that the following
# shufb cannot forward from the store buffer.
option(RES_SPU_NEON_LEAN "Lifted SPU code with the lean NEON shufb / float compares / controls" ON)
# RES_PPU_FLAG_WAIT: the main thread's job-flag wait and its wait for SPU job
# progress (func_00088BAC) sleep on the watched line with WFE instead of
# spinning (port/flagwait.cpp, tools/ppu_entry_hooks.py; RES_FLAG_WAIT=0 /
# RES_PROGRESS_WAIT=0 turn each off at run time). Only game.self v1.7 has
# those addresses (not EBOOT).
if(DEFINED RES_ANDROID_LIB AND NOT RES_ANDROID_LIB STREQUAL "game")
    set(_res_flag_wait_default OFF)
else()
    set(_res_flag_wait_default ON)
endif()
option(RES_PPU_FLAG_WAIT "Main-thread job-flag wait in WFE" ${_res_flag_wait_default})

# Target flags (opt-in; K2XPC's build sets a baseline ISA and no stack
# protector for its lifted code). The NDK's default target is plain armv8-a,
# so every atomic is a call to an outline helper (__aarch64_swp4_acq and
# friends: 0.5% of all CPU in a level 52 profile, the SPU lock-line spinlock
# among them), the CRC32C texture hashes and hardware half floats are not
# used, and every TU carries -fstack-protector-strong.
#   RES_CPU_ARCH="-march=armv8.2-a"  inline LSE atomics, CRC32C, FP16
#                                    (the device must be ARMv8.2 or later)
#   RES_NO_STACK_PROTECTOR=ON        no stack canaries
# Both together measured +2.3 fps in level 52 (29.3 vs 27.0 at the same CPU
# clock, three runs each, worst 5 s 25.3 vs 22.4) on an ARMv9 tablet.
set(RES_CPU_ARCH "" CACHE STRING "Extra target flags for every TU, e.g. -march=armv8.2-a")
option(RES_NO_STACK_PROTECTOR "Build without -fstack-protector-strong" OFF)
if(RES_CPU_ARCH)
    separate_arguments(_res_cpu_arch UNIX_COMMAND "${RES_CPU_ARCH}")
    add_compile_options(${_res_cpu_arch})
    message(STATUS "CPU target flags: ${RES_CPU_ARCH}")
endif()
if(RES_NO_STACK_PROTECTOR)
    add_compile_options(-fno-stack-protector)
    message(STATUS "Stack protector: off")
endif()

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../port" port)
