cmake_minimum_required(VERSION 3.20)
project(ResistanceRecomp
    VERSION 0.1.0
    LANGUAGES C CXX
    DESCRIPTION "Recompiled PS3 game project (ps3recomp)"
)

# ---------------------------------------------------------------------------
# Standards
# ---------------------------------------------------------------------------
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Prefer Ninja if available
if(NOT CMAKE_GENERATOR MATCHES "Ninja" AND NOT DEFINED ENV{CMAKE_GENERATOR})
    message(STATUS "Tip: use -G Ninja for faster builds")
endif()

# ---------------------------------------------------------------------------
# The two directories this project is built from
# ---------------------------------------------------------------------------
# PS3RECOMP_DIR is the toolkit checkout: include/, runtime/, libs/, tools/.
# RECOMP_DIR is where the lifter's output for THIS game lives. They are
# separate on purpose -- a port keeps its generated code in its own tree and
# points at whatever toolkit checkout it is building against:
#
#   cmake -B build -G Ninja \
#         -DPS3RECOMP_DIR=/path/to/ps3recomp \
#         -DRECOMP_DIR=/path/to/my_game/recompiled
#
if(NOT DEFINED PS3RECOMP_DIR)
    # Default: this project is still sitting inside ps3recomp/templates/project/
    get_filename_component(PS3RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../" ABSOLUTE)
endif()
get_filename_component(PS3RECOMP_DIR "${PS3RECOMP_DIR}" ABSOLUTE)

set(RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/recompiled" CACHE PATH
    "Directory holding the lifter's output: ppu_recomp.h and the lifted sources")
get_filename_component(RECOMP_DIR "${RECOMP_DIR}" ABSOLUTE)

message(STATUS "ps3recomp SDK:   ${PS3RECOMP_DIR}")
message(STATUS "Lifted output:   ${RECOMP_DIR}")

if(NOT EXISTS "${RECOMP_DIR}/ppu_recomp.h")
    message(FATAL_ERROR
        "No ppu_recomp.h in ${RECOMP_DIR}.\n"
        "That header and the lifted sources beside it are what "
        "tools/ppu_lifter.py writes. Run the lifter, drop its output there, "
        "or point -DRECOMP_DIR= at wherever it already is.")
endif()

# The lifted translation units. A game's lift is hundreds of generated files,
# so they are globbed rather than listed; re-run CMake after a fresh lift.
file(GLOB RECOMP_SOURCES CONFIGURE_DEPENDS
    "${RECOMP_DIR}/*.c"
    "${RECOMP_DIR}/*.cpp"
)
if(NOT RECOMP_SOURCES)
    message(FATAL_ERROR
        "${RECOMP_DIR} has a ppu_recomp.h but no .c or .cpp beside it. The "
        "lifted functions and the function table live in those; without them "
        "there is nothing to run.")
endif()
list(LENGTH RECOMP_SOURCES RECOMP_SOURCE_COUNT)
message(STATUS "Lifted sources:  ${RECOMP_SOURCE_COUNT} file(s)")

# RES_PPU_FLAG_WAIT (set by the Android build): the main thread's job-flag wait
# (func_000B7DFC, game.self v1.7) sleeps on the flag with WFE instead of
# spinning (port/flagwait.cpp). tools/ppu_entry_hooks.py copies the TU that
# defines its delay function (func_000B7C68) into the build directory with an
# entry hook; the lift is not touched. Runs before RES_PPU_REG_LOCALS, which
# then rewrites the hooked copy.
if(RES_PPU_FLAG_WAIT)
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
    endif()
    set(_fw_dir "${CMAKE_CURRENT_BINARY_DIR}/ppu_entry_hooks")
    set(_fw_tool "${PS3RECOMP_DIR}/tools/ppu_entry_hooks.py")
    file(MAKE_DIRECTORY "${_fw_dir}")
    # FUNC=HOOK: func_000B7C68 is the job-flag wait's delay; func_000D8718 the
    # delay of the wait for SPU job progress (func_00088BAC), among others --
    # res_spu_progress_wait acts only on that caller.
    set(_fw_hooks func_000B7C68=res_flag_wait func_000D8718=res_spu_progress_wait)
    set(_fw_sources)
    foreach(_h IN LISTS _fw_hooks)
        string(REGEX REPLACE "=.*" "" _f "${_h}")
        set(_fw_found_${_f} 0)
    endforeach()
    foreach(_src IN LISTS RECOMP_SOURCES)
        get_filename_component(_name "${_src}" NAME)
        set(_fw_args)
        if(_name MATCHES "^ppu_recomp_[0-9]+\\.cpp$")
            foreach(_h IN LISTS _fw_hooks)
                string(REGEX REPLACE "=.*" "" _f "${_h}")
                file(STRINGS "${_src}" _fw_hit REGEX "^void ${_f}\\(ppu_context\\* ctx\\) {$")
                if(_fw_hit)
                    list(APPEND _fw_args --hook "${_h}")
                    math(EXPR _fw_found_${_f} "${_fw_found_${_f}} + 1")
                endif()
            endforeach()
        endif()
        if(_fw_args)
            add_custom_command(
                OUTPUT "${_fw_dir}/${_name}"
                COMMAND "${Python3_EXECUTABLE}" "${_fw_tool}" "${_src}" -o "${_fw_dir}/${_name}" ${_fw_args}
                DEPENDS "${_src}" "${_fw_tool}"
                COMMENT "PPU entry hooks: ${_name}"
                VERBATIM)
            list(APPEND _fw_sources "${_fw_dir}/${_name}")
        else()
            list(APPEND _fw_sources "${_src}")
        endif()
    endforeach()
    foreach(_h IN LISTS _fw_hooks)
        string(REGEX REPLACE "=.*" "" _f "${_h}")
        if(NOT _fw_found_${_f} EQUAL 1)
            message(FATAL_ERROR "RES_PPU_FLAG_WAIT: ${_f} defined in ${_fw_found_${_f}} lifted TUs (want 1)")
        endif()
    endforeach()
    set(RECOMP_SOURCES ${_fw_sources})
    message(STATUS "PPU flag wait:   on (${_fw_dir}: ${_fw_hooks})")
endif()

# RES_PPU_REG_LOCALS (set by the Android build): compile each lifted function
# with the guest registers it touches in C locals instead of ctx->gpr[] etc.
# tools/ppu_reg_locals.py rewrites a copy of every ppu_recomp_NNN.cpp into the
# build directory; the lift itself is not touched, and the copy is remade when
# the lift or the pass changes. Registers are written back to the context
# before anything that can see it (calls, syscalls, returns) and re-read after,
# so the runtime sees the same context at every such point. Checked function
# by function against the original with a differential fuzz (0 mismatches over
# the v1.7 game's 12 TUs with strict FP; without strict FP the only differences
# are signaling-NaN quiet bits, where the rewrite is the closer one to Cell).
if(RES_PPU_REG_LOCALS)
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
    endif()
    set(_rl_dir "${CMAKE_CURRENT_BINARY_DIR}/ppu_reg_locals")
    set(_rl_tool "${PS3RECOMP_DIR}/tools/ppu_reg_locals.py")
    file(MAKE_DIRECTORY "${_rl_dir}")
    set(_rl_sources)
    foreach(_src IN LISTS RECOMP_SOURCES)
        get_filename_component(_name "${_src}" NAME)
        if(_name MATCHES "^ppu_recomp_[0-9]+\\.cpp$")
            add_custom_command(
                OUTPUT "${_rl_dir}/${_name}"
                COMMAND "${Python3_EXECUTABLE}" "${_rl_tool}" "${_src}" -o "${_rl_dir}/${_name}"
                DEPENDS "${_src}" "${_rl_tool}"
                COMMENT "PPU registers as locals: ${_name}"
                VERBATIM)
            list(APPEND _rl_sources "${_rl_dir}/${_name}")
        else()
            list(APPEND _rl_sources "${_src}")
        endif()
    endforeach()
    set(RECOMP_SOURCES ${_rl_sources})
    message(STATUS "PPU reg locals:  on (${_rl_dir})")
endif()

# RES_PPU_MUSTTAIL (Android build, opt-in): every guest tail call the lifter
# writes as a trampoline store + return becomes [[clang::musttail]] return
# func(ctx), and DRAIN_TRAMPOLINE after each call becomes empty
# (tools/ppu_musttail.py, idea from K2XPC via the inFAMOUS 2 port). Only lifted
# code sets the trampoline, so every lifted TU goes through it; runs last, on
# the outputs of the passes above. TU 011: blr 5066 -> 0, -2% instructions.
if(RES_PPU_MUSTTAIL)
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
    endif()
    set(_mt_dir "${CMAKE_CURRENT_BINARY_DIR}/ppu_musttail")
    set(_mt_tool "${PS3RECOMP_DIR}/tools/ppu_musttail.py")
    file(MAKE_DIRECTORY "${_mt_dir}")
    set(_mt_sources)
    foreach(_src IN LISTS RECOMP_SOURCES)
        get_filename_component(_name "${_src}" NAME)
        if(_name MATCHES "^ppu_recomp_[0-9]+\\.cpp$")
            add_custom_command(
                OUTPUT "${_mt_dir}/${_name}"
                COMMAND "${Python3_EXECUTABLE}" "${_mt_tool}" "${_src}" -o "${_mt_dir}/${_name}"
                DEPENDS "${_src}" "${_mt_tool}"
                COMMENT "PPU musttail: ${_name}"
                VERBATIM)
            list(APPEND _mt_sources "${_mt_dir}/${_name}")
        else()
            list(APPEND _mt_sources "${_src}")
        endif()
    endforeach()
    set(RECOMP_SOURCES ${_mt_sources})
    message(STATUS "PPU musttail:    on (${_mt_dir})")
endif()

# ---------------------------------------------------------------------------
# ps3recomp runtime library
# ---------------------------------------------------------------------------
# Built from source as a subdirectory rather than imported as a prebuilt
# archive. A static library carries none of its own link requirements, so an
# imported one arrives without SDL2, pthreads, the Metal frameworks or the
# Winsock/XInput imports -- the link then fails on every platform for a
# different reason. add_subdirectory hands all of that over with the target.
add_subdirectory("${PS3RECOMP_DIR}" "${CMAKE_BINARY_DIR}/ps3recomp_sdk"
                 EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# The HLE NID table
# ---------------------------------------------------------------------------
# Maps each firmware import NID onto the handler in the runtime that answers
# it. A port may keep a hand-curated one beside its lift; otherwise generate
# the canonical every-module table, which is what the toolkit's own boot
# harness uses.
if(EXISTS "${RECOMP_DIR}/ppu_hle_nids.cpp")
    set(HLE_NID_TABLE "${RECOMP_DIR}/ppu_hle_nids.cpp")
    message(STATUS "HLE NID table:   ${HLE_NID_TABLE}")
else()
    # tools/nid_database.py needs 3.10 (`int | None`); without a minimum, CMake
    # takes the Command Line Tools' Python3.framework 3.9 before PATH.
    find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
    set(HLE_NID_TABLE "${CMAKE_CURRENT_BINARY_DIR}/ppu_hle_nids.cpp")
    # The generator discovers handlers from library definitions. Rebuild when
    # an existing module changes, and reconfigure when a new module is added.
    file(GLOB_RECURSE HLE_NID_SOURCES CONFIGURE_DEPENDS
        "${PS3RECOMP_DIR}/libs/*.c")
    # A removed input cannot make the output older than a remaining dependency.
    # Track the list itself so deletions also remove stale handler references.
    set(HLE_NID_SOURCE_LIST "${CMAKE_CURRENT_BINARY_DIR}/hle_nid_sources.txt")
    file(GENERATE OUTPUT "${HLE_NID_SOURCE_LIST}" CONTENT "${HLE_NID_SOURCES}\n")
    add_custom_command(
        OUTPUT "${HLE_NID_TABLE}"
        COMMAND "${Python3_EXECUTABLE}"
                "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
                --out "${HLE_NID_TABLE}" --all
        DEPENDS "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
                "${PS3RECOMP_DIR}/tools/nid_database.py"
                ${HLE_NID_SOURCES} "${HLE_NID_SOURCE_LIST}"
        COMMENT "Generating the HLE NID -> handler table")
    message(STATUS "HLE NID table:   generated (every module)")
endif()

# ---------------------------------------------------------------------------
# The game executable
# ---------------------------------------------------------------------------
# The PPU boot scaffold is compiled here rather than taken from the runtime
# library: every one of these files #includes the lifter's per-game
# ppu_recomp.h, so they can only be built against a particular lift.
set(PS3RECOMP_SCAFFOLD
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_hle.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_fs.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_sysprx.cpp"
    # Host side of the lifter's --sjlj (a title's setjmp/longjmp); unused
    # without it.
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_sjlj.c"
)

# ---------------------------------------------------------------------------
# Lifted SPU images (optional)
# ---------------------------------------------------------------------------
# A title that runs SPU work gets its images lifted into <SPU_DIR>/<image>/ by
# tools/spu_lifter.py, with a registration TU generated by
# tools/build_spu_workloads.py. cellSpurs dispatches them by content
# fingerprint, so the generated table is keyed to the images THIS build ships:
# a table generated from another release registers signatures that can never
# match, which is worse than shipping none. Both the table and the job-module
# registry self-register from constructors and are therefore optional -- a tree
# that has not lifted its SPU images yet configures and links without them.
set(SPU_DIR "${CMAKE_CURRENT_SOURCE_DIR}/spu" CACHE PATH
    "Directory holding the lifted SPU images (<SPU_DIR>/<image>/spu_recomp.c)")
option(PORT_ENABLE_SPU "Compile and register the title's lifted SPU images" ON)

set(PORT_SPU_INPUTS "" CACHE STRING
    "Input files to scan for all embedded SPU ELF programs (semicolon-separated decrypted ELF/PRX/data paths)")
set(SPU_SOURCES "")
if(PORT_ENABLE_SPU AND PORT_SPU_INPUTS)
    include("${PS3RECOMP_DIR}/cmake/PS3RecompSPU.cmake")
    ps3recomp_generate_spu("${CMAKE_CURRENT_BINARY_DIR}/generated_spu" ${PORT_SPU_INPUTS})
    list(APPEND SPU_SOURCES ${SPU_GENERATED_SOURCES}
         "${PS3RECOMP_DIR}/runtime/spu/spu_dispatch_mt.c")
elseif(PORT_ENABLE_SPU)
    file(GLOB SPU_LIFTED CONFIGURE_DEPENDS "${SPU_DIR}/*/spu_recomp.c")
    if(SPU_LIFTED)
        list(LENGTH SPU_LIFTED SPU_IMAGE_COUNT)
        message(STATUS "Lifted SPU:      ${SPU_IMAGE_COUNT} image(s)")
        # RES_SPU_COUNTDOWN (set by the Android build): the SPU code's bare
        # countdown delay loops become spu_countdown() (runtime/spu/
        # spu_countdown.h: same registers, and the wait sleeps in WFE until
        # the reserved line changes instead of spinning a core). The rewrite
        # goes to a copy in the build directory; the lift is not touched.
        if(RES_SPU_COUNTDOWN)
            if(NOT Python3_EXECUTABLE)
                find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
            endif()
            set(_cd_tool "${PS3RECOMP_DIR}/tools/spu_countdown.py")
            set(_cd_sources)
            foreach(_src IN LISTS SPU_LIFTED)
                get_filename_component(_img_dir "${_src}" DIRECTORY)
                get_filename_component(_img "${_img_dir}" NAME)
                set(_out "${CMAKE_CURRENT_BINARY_DIR}/spu_countdown/${_img}/spu_recomp.c")
                add_custom_command(
                    OUTPUT "${_out}"
                    COMMAND "${Python3_EXECUTABLE}" "${_cd_tool}" "${_src}" "${_out}"
                    DEPENDS "${_src}" "${_cd_tool}"
                    COMMENT "SPU countdown loops: ${_img}"
                    VERBATIM)
                list(APPEND _cd_sources "${_out}")
            endforeach()
            set(SPU_LIFTED ${_cd_sources})
            message(STATUS "SPU countdown:   on")
        endif()
        # RES_SPU_PROMOTE_REGS (Android build, opt-in): SPU registers a lifted
        # function uses become C locals, written back to the context only
        # around calls that can see it (tools/spu_promote_regs.py, the
        # promote_registers pass of the Heavenly Sword port). Again a copy in
        # the build directory, chained after RES_SPU_COUNTDOWN.
        # RES_SPU_PROMOTE_SELECT (default ON): only where it pays, loops without a
        # call in their body and register-dense straight-line functions (--select;
        # job 0884 0x4608 369 -> 224 instructions per pass, see the tool).
        if(RES_SPU_PROMOTE_REGS)
            if(NOT Python3_EXECUTABLE)
                find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
            endif()
            set(_pr_tool "${PS3RECOMP_DIR}/tools/spu_promote_regs.py")
            if(NOT DEFINED RES_SPU_PROMOTE_SELECT OR RES_SPU_PROMOTE_SELECT)
                set(_pr_select "--select")
            else()
                set(_pr_select "")
            endif()
            set(_pr_sources)
            foreach(_src IN LISTS SPU_LIFTED)
                get_filename_component(_img_dir "${_src}" DIRECTORY)
                get_filename_component(_img "${_img_dir}" NAME)
                if(RES_SPU_PROMOTE_EXCLUDE AND _img MATCHES "${RES_SPU_PROMOTE_EXCLUDE}")
                    list(APPEND _pr_sources "${_src}")
                    continue()
                endif()
                set(_out "${CMAKE_CURRENT_BINARY_DIR}/spu_promote/${_img}/spu_recomp.c")
                add_custom_command(
                    OUTPUT "${_out}"
                    COMMAND "${Python3_EXECUTABLE}" "${_pr_tool}" "${_src}" "${_out}"
                            --header-dir "${SPU_DIR}/${_img}" ${_pr_select}
                    DEPENDS "${_src}" "${_pr_tool}"
                    COMMENT "SPU register promotion: ${_img}"
                    VERBATIM)
                list(APPEND _pr_sources "${_out}")
            endforeach()
            set(SPU_LIFTED ${_pr_sources})
            message(STATUS "SPU promote:     on ${_pr_select}")
        endif()
        # RES_SPU_FP_HOIST (Android build, opt-in, with RES_SPU_FP_RELAXED): the
        # relaxed float ops lose their per-op FPCR check (-DSPU_FP_RZ_HOISTED);
        # tools/spu_fp_hoist.py puts SPU_FP_RZ() on entry, after labels and after
        # anything that can change the mode, in each function with a float op.
        # Chained last (after countdown and promotion).
        if(RES_SPU_FP_HOIST AND RES_SPU_FP_RELAXED)
            if(NOT Python3_EXECUTABLE)
                find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
            endif()
            set(_fh_tool "${PS3RECOMP_DIR}/tools/spu_fp_hoist.py")
            set(_fh_sources)
            foreach(_src IN LISTS SPU_LIFTED)
                get_filename_component(_img_dir "${_src}" DIRECTORY)
                get_filename_component(_img "${_img_dir}" NAME)
                set(_out "${CMAKE_CURRENT_BINARY_DIR}/spu_fphoist/${_img}/spu_recomp.c")
                add_custom_command(
                    OUTPUT "${_out}"
                    COMMAND "${Python3_EXECUTABLE}" "${_fh_tool}" "${_src}" "${_out}"
                            --header-dir "${SPU_DIR}/${_img}"
                    DEPENDS "${_src}" "${_fh_tool}"
                    COMMENT "SPU FP mode hoist: ${_img}"
                    VERBATIM)
                list(APPEND _fh_sources "${_out}")
            endforeach()
            set(SPU_LIFTED ${_fh_sources})
            message(STATUS "SPU FP hoist:    on")
        endif()
        # The musttail indirect-branch fast path. Excluded from the runtime
        # library on purpose (see the SDK root CMakeLists): it must be built
        # here, by clang, or the tail call degrades to a plain call and a guest
        # loop that branches indirectly walks the thread stack off its guard
        # page a few thousand iterations in.
        list(APPEND SPU_SOURCES ${SPU_LIFTED}
             "${PS3RECOMP_DIR}/runtime/spu/spu_dispatch_mt.c")
        # Generated beside the lift; each is present only once its generator
        # has been run, so each is included only if it is actually here.
        foreach(gen IN ITEMS spu_workloads.c jobmods_register.c taskset_policy_bytes.c)
            if(EXISTS "${SPU_DIR}/${gen}")
                list(APPEND SPU_SOURCES "${SPU_DIR}/${gen}")
            else()
                message(STATUS "  (no ${gen} -- not registered)")
            endif()
        endforeach()
    else()
        message(STATUS "Lifted SPU:      none found in ${SPU_DIR}")
    endif()
endif()

set(RES_PORT_SOURCES
    main.cpp
    stubs.cpp
    patches.cpp
    mouselook.cpp
    spinwait.cpp
    flagwait.cpp
    ${PS3RECOMP_SCAFFOLD}
    ${HLE_NID_TABLE}
    ${RECOMP_SOURCES}
    ${SPU_SOURCES}
)
if(ANDROID)
    # Android (experimental, android/): each executable of the pair is a shared
    # library SDLActivity loads after libSDL2.so and enters through SDL_main:
    # the EBOOT (front end) is libmain.so, the game.self (campaign) libgame.so,
    # each in its own Activity and process (exitspawn starts the other one).
    # res_android.cpp sets up the folders, the environment and the log that
    # tools/play.sh provides on the Mac; res_touch.cpp is the on-screen pad.
    set(RES_ANDROID_LIB "main" CACHE STRING "Android library name: main (EBOOT) or game (game.self)")
    add_library(${PROJECT_NAME} SHARED ${RES_PORT_SOURCES} res_android.cpp res_touch.cpp)
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME ${RES_ANDROID_LIB})
    target_compile_definitions(${PROJECT_NAME} PRIVATE RES_ANDROID_ROLE="${RES_ANDROID_LIB}")
    target_link_libraries(${PROJECT_NAME} PRIVATE SDL2::SDL2 log android)
    # Android 15+ devices may use 16 KB pages: every LOAD segment must be aligned to it.
    # -Bsymbolic-functions binds internal runtime/PPU/SPU calls PC-relative without PLT indirection.
    # RES_PPU_DSO_LOCAL: -Bsymbolic binds data references inside the library
    # too, so the linker can relax their GOT loads to PC-relative addresses
    # (each library is its own process; nothing interposes on its globals).
    if(RES_PPU_DSO_LOCAL)
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--gc-sections" "-Wl,-Bsymbolic")
    else()
        target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--gc-sections" "-Wl,-Bsymbolic-functions")
    endif()
else()
    add_executable(${PROJECT_NAME} ${RES_PORT_SOURCES})
endif()

# The lifted SPU sources use bare #include "spu_context.h". Scope that include
# directory (and their flags) to those TUs alone: adding it to the whole target
# changes the compile command of every lifted PPU TU, and those are large enough
# that the needless rebuild is measured in tens of minutes.
#   SPU_USE_DISPATCH_MT -- route SPU_IB_DISPATCH through the musttail path.
#   SPU_LS_NO_DBG       -- (RES_SPU_FAST, on by default) no debug probe or LS
#                          watch on each local-store access (spu_context.h):
#                          they kept every guest register in memory around every
#                          load and store. Turn it off for SPU_LS_WATCH,
#                          SPU_SMC_WATCH or SPU_LS_LOWREAD.
#   SPU_FP_NATIVE_ALWAYS -- (RES_SPU_FP_NATIVE_ALWAYS, Android opt-in) float
#                          ops take the native round-to-zero path without the
#                          run-time SPU_FP_NATIVE test (spu_helpers.h): the cold
#                          calls behind that test spilled the vector registers
#                          of whole loops.
#   SPU_FP_RELAXED      -- (RES_SPU_FP_RELAXED, Android opt-in) single-precision
#                          add/mul/fma as the bare NEON instruction in RZ with
#                          flush-to-zero, without the exact path's fix-ups
#                          (spu_helpers.h; RPCS3's "approximate xfloat").
#   -O2                 -- the target-wide -O1 exists for the huge PPU TUs; the
#                          SPU sources are small and decode-hot, so they get
#                          full optimization. The last -O on the line wins.
option(RES_SPU_FAST "Lifted SPU code without the local-store debug probes" ON)
if(SPU_SOURCES)
    set(_spu_defs SPU_USE_DISPATCH_MT)
    if(RES_SPU_FAST)
        list(APPEND _spu_defs SPU_LS_NO_DBG)
    endif()
    if(RES_SPU_FP_NATIVE_ALWAYS OR RES_SPU_FP_RELAXED)
        list(APPEND _spu_defs SPU_FP_NATIVE_ALWAYS)
        message(STATUS "SPU FP native:   always")
    endif()
    if(RES_SPU_FP_RELAXED)
        list(APPEND _spu_defs SPU_FP_FZ)
    endif()
    # RES_SPU_NEON_LEAN (opt-in): shufb without its four rev32, the float
    # compares as int32 NEON keys, generate-controls as one vector select
    # (spu_helpers.h SPU_NEON_LEAN; runtime/spu/tests/test_spu_neon_lean.c).
    if(RES_SPU_NEON_LEAN)
        list(APPEND _spu_defs SPU_NEON_LEAN)
        message(STATUS "SPU NEON lean:   on")
    endif()
    set_source_files_properties(${SPU_SOURCES} PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu"
        COMPILE_DEFINITIONS "${_spu_defs}")
    if(NOT MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties(${SPU_SOURCES} PROPERTIES COMPILE_OPTIONS "-O2")
    endif()
    # RES_SPU_FP_RELAXED: per image, after the common definitions above (which
    # set_source_files_properties would otherwise overwrite). Images listed in
    # RES_SPU_FP_RELAXED_EXCLUDE (a regex on the path) stay on the exact path:
    # 3be5f75fbc4c loads 0x7FFFFFFE, an SPU extended-range float (~6.8e38, a
    # "max distance" sentinel) that is a NaN to NEON, ahead of its float ops.
    if(RES_SPU_FP_RELAXED)
        set(_rx_n 0)
        set(_rx_ex "${RES_SPU_FP_RELAXED_EXCLUDE}")
        if(NOT _rx_ex)
            set(_rx_ex "^$")
        endif()
        # RES_SPU_FP_RELAXED_GUARD (a regex on the path, before the exclusions):
        # those images take the relaxed path with its two lane checks
        # (SPU_FP_RELAXED_GUARD, spu_helpers.h): exact results, extended range
        # included, at a fraction of the exact path's cost.
        set(_rx_gd "${RES_SPU_FP_RELAXED_GUARD}")
        set(_rx_gn 0)
        foreach(_src IN LISTS SPU_SOURCES)
            if(NOT _src MATCHES "spu_recomp\\.c$")
                continue()
            endif()
            if(_rx_gd AND _src MATCHES "${_rx_gd}")
                set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_FP_RELAXED SPU_FP_RELAXED_GUARD)
                if(RES_SPU_FP_HOIST AND _src MATCHES "/spu_fphoist/")
                    set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_FP_RZ_HOISTED)
                endif()
                math(EXPR _rx_gn "${_rx_gn} + 1")
            elseif(NOT _src MATCHES "${_rx_ex}")
                set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_FP_RELAXED)
                if(RES_SPU_FP_HOIST AND _src MATCHES "/spu_fphoist/")
                    set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_FP_RZ_HOISTED)
                endif()
                math(EXPR _rx_n "${_rx_n} + 1")
            endif()
        endforeach()
        message(STATUS "SPU FP relaxed:  ${_rx_n} image(s) (bare NEON in RZ+FZ; exact: ${RES_SPU_FP_RELAXED_EXCLUDE}; guarded: ${_rx_gn} ${RES_SPU_FP_RELAXED_GUARD})")
    endif()
endif()

# app.rc carries the icon, the version block and the manifest, and needs a
# resource compiler. Listing it as a source on a host that has none is not a
# link error, it is a "no rule to make" for a file nothing can consume.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/app.rc")
    target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/app.rc")
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    "${RECOMP_DIR}"                            # the generated ppu_recomp.h
    "${PS3RECOMP_DIR}/include"
    "${PS3RECOMP_DIR}/runtime/ppu"
    "${PS3RECOMP_DIR}/runtime/spu"
    "${PS3RECOMP_DIR}/runtime/memory"
    "${PS3RECOMP_DIR}/runtime/syscalls"
    "${PS3RECOMP_DIR}/runtime/platform"        # win32_compat.h and friends
    "${PS3RECOMP_DIR}/libs/video"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    ps3recomp_runtime
)

# The runtime is C++, and on Apple also Objective-C. Letting CMake infer the
# link language from the generated C would leave the C++ standard library out.
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

# Windows system import libraries. dbghelp symbolizes crash-handler addresses
# against the PDB, user32 and gdi32 are what the backend's window and its GDI
# present are made of, and winmm is timeBeginPeriod. None of the four names
# anything a POSIX linker can find; the D3D12 backend's own imports come in
# through the #pragma comment(lib) in libs/video/rsx_d3d12_backend.c.
if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        dbghelp
        user32
        gdi32
        winmm
    )
endif()

# ---------------------------------------------------------------------------
# Compiler-specific flags
# ---------------------------------------------------------------------------
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${PROJECT_NAME} PRIVATE
        -Wall -Wextra -Wno-unused-parameter
        -fno-strict-aliasing
        # The lift spells PPC arithmetic as signed C arithmetic, which must wrap;
        # without this, clang exploits overflow UB (e.g. folds "x*x < 0" to false).
        -fwrapv
        # The target-wide -O1 the SPU note above relies on. Without it a build
        # configured with no CMAKE_BUILD_TYPE compiled every lifted PPU TU at
        # -O0: each static inline helper (ppc_rlw64, vmx_w, vm_read32_inl) is
        # a real call that spills to the stack, and those calls were most of
        # the PPU thread's profile. -O1 keeps the huge TUs' build time sane.
        $<$<NOT:$<CONFIG:Debug>>:-O1>
    )
elseif(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W3 /wd4100 /wd4244 /wd4267
        /Zc:__cplusplus         # report correct __cplusplus value
        # ppu_recomp.h defines PPU_FENCE, the lowering of the guest's
        # sync/lwsync/eieio/isync, and in C that is <stdatomic.h>. The lifter
        # writes C++ by default, but --single-file writes ppu_recomp.c, and a
        # port that took it would not compile without this. The runtime's own
        # build already carries the same flag for the same reason.
        /experimental:c11atomics
    )
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        _CRT_SECURE_NO_WARNINGS
    )
endif()

# The lifted translation units are machine-generated and can run to hundreds of
# thousands of lines each, so they get their own flags:
#
#   - warnings off. They are about generated code and nobody will act on them,
#     and at this volume they bury the diagnostics that matter.
#   - no floating-point contraction. arm64 fuses a multiply and an add by
#     default; a PPC fmadd is spelt as one where the lifter means one.
#   - /bigobj on MSVC. A single lifted file routinely passes the 65,536-section
#     limit of the default object format.
if(MSVC)
    set_source_files_properties(${RECOMP_SOURCES} PROPERTIES
        COMPILE_OPTIONS "/w;/bigobj")
else()
    set_source_files_properties(${RECOMP_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-w;-ffp-contract=off")
endif()
# The NDK puts -g on every compile; on the lifted chunks that multiplies the
# compiler's memory and the object size for symbols nobody reads (PES port).
if(ANDROID)
    set_property(SOURCE ${RECOMP_SOURCES} APPEND PROPERTY COMPILE_OPTIONS "-g0")
    # ppu_dso_local.h has the why: the accessors' globals without the GOT.
    if(RES_PPU_DSO_LOCAL)
        set_property(SOURCE ${RECOMP_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
            "-include" "${CMAKE_CURRENT_SOURCE_DIR}/ppu_dso_local.h")
    endif()
endif()

# ---------------------------------------------------------------------------
# The window (macOS)
# ---------------------------------------------------------------------------
# exitspawn replaces this executable with the other build (stubs.cpp), and a
# window goes away with the process image that opened it. `Resistance` holds
# the window for the whole session instead: it runs ResistanceRecomp with
# PS3RECOMP_HOST_SURFACES set, the Metal backend renders into IOSurfaces it
# shares (libs/video/rsx_host_surface.h), and the image an exec brings up
# attaches to the same window again. One Objective-C file and no runtime
# library, so it builds in seconds. tools/play.sh starts the game through it:
#
#   build/BCUS98107/Resistance build/BCUS98107/ResistanceRecomp game/BCUS98107/EBOOT.elf
if(APPLE)
    enable_language(OBJC)
    add_executable(Resistance "${PS3RECOMP_DIR}/tools/host_window/host_window.m")
    target_include_directories(Resistance PRIVATE "${PS3RECOMP_DIR}/libs/video")
    target_compile_definitions(Resistance PRIVATE HOST_WINDOW_TITLE="Resistance: Fall of Man")
    target_compile_options(Resistance PRIVATE -fobjc-arc -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(Resistance PRIVATE
        "-framework AppKit" "-framework Metal" "-framework QuartzCore" "-framework IOSurface")
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
if(NOT ANDROID)
    install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
endif()
if(APPLE)
    install(TARGETS Resistance RUNTIME DESTINATION bin)
endif()
