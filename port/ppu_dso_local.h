/* Force-included into the lifted PPU sources when RES_PPU_DSO_LOCAL is on
 * (the Android build, android/CMakeLists.txt).
 *
 * The inline guest accessors in the generated ppu_recomp.h read these runtime
 * globals on every guest load and store. In a -fPIC shared library a plain
 * extern is preemptible, so each read first loads the variable's address from
 * the GOT: one extra load per access, and the compiler reloads it after every
 * guest store because the store may alias it. Declaring them hidden before
 * ppu_recomp.h does tells the compiler they are defined in this same library
 * (the runtime is linked statically into libgame.so / libmain.so), so they are
 * addressed PC-relative. TU 001 of the v1.7 game: 162,957 GOT loads -> 146.
 *
 * Only valid when the runtime and the lifted code are in the same shared
 * object. On Android each library runs in its own process (res_android.cpp),
 * and nothing outside the library refers to these names. */
#ifndef RES_PPU_DSO_LOCAL_H
#define RES_PPU_DSO_LOCAL_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#pragma GCC visibility push(hidden)
extern uint8_t*      vm_base;
extern int           vm_inline_ok;
extern uint32_t      ppu_vm_size;
extern uint32_t      ppu_hle_inject_base;
extern int           vm_store_inline_ok;
extern uint32_t      g_barrier_sync_watch;
extern int           g_dmaring_on;
extern int           g_spu_coh_armed;
extern unsigned char g_spu_coh_bitmap[];
extern unsigned char ppu_mem_gate_rd[65536];   /* PPU_MEM_GATE (RES_PPU_MEM_GATE) */
extern unsigned char ppu_mem_gate_wr[65536];
#pragma GCC visibility pop
#ifdef __cplusplus
}
#endif
#endif
