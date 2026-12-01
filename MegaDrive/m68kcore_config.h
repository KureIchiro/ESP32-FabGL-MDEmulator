/* m68kcore_config.h - the Mega Drive sketch's settings for m68kcore (MD_M68K_CORE 1) */
#ifndef M68KCORE_CONFIG_H
#define M68KCORE_CONFIG_H
#include <stdint.h>
void md_core_waitskip(uint32_t head, uint32_t br);
#define M68KCORE_BRANCH_HOOK(c, target, branch) md_core_waitskip((target), (branch))
#define M68KCORE_BRANCH_HOOK_MAX 24
#ifndef MD_M68K_STEP
#define MD_M68K_STEP 2
#endif
#define M68KCORE_FAST_EXC (MD_M68K_STEP >= 2)
#define M68KCORE_RAM_TABLES (MD_M68K_STEP >= 2)
#define M68KCORE_FAST_COLD (MD_M68K_STEP >= 3)
#if defined(BOARD_HAS_PSRAM) && !defined(EMU_PSRAM_NO_ERRATA_FIX)
#define M68KCORE_HOT_SMALL 1
#endif
#endif
