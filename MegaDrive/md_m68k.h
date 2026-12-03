/* ============================================================================
 *  md_m68k.h - 2026-11-20 MegaDrive for TTGO VGA32: the Mega Drive side of the 68000 core.
 *  Included at the end of m68k.h. 2026-12-03: m68kcore only (md_m68kcore.c; Musashi taken out).
 *   - ROM (byte-swapped words) and 68000 RAM, read / written by the bus functions without a call
 *   - Gwenesis counts time in master clocks (68000 clock x 7): m68k.cycles, m68k_run(), m68k_cycles_master()
 *   - the wait-loop fast-forward (MD_WAITSKIP, md_m68kcore.c)
 *  GPLv3 (part of this sketch, LICENSE). m68kcore.c / m68kcore.h are under the MIT license.
 * ============================================================================ */
#ifndef MD_M68K_H
#define MD_M68K_H
#include "m68kcore_config.h"

#ifdef ARDUINO
#include <esp_attr.h>
#define MD_M68K_FAST IRAM_ATTR
#else
#define MD_M68K_FAST
#endif

#define MD_M68K_MCLK 7

#define ROM_SWAP
extern unsigned char *ROM_DATA;
extern unsigned char *M68K_RAM;
extern unsigned int md_rom_size;

#define FETCH8ROM(A)   (ROM_DATA[(A) ^ 1])
#define FETCH16ROM(A)  (*(unsigned short *)&ROM_DATA[(A)])
#define FETCH8RAM(A)   (M68K_RAM[((A) ^ 1) & 0xFFFF])
#define FETCH16RAM(A)  (*(unsigned short *)&M68K_RAM[(A) & 0xFFFF])
#define WRITE8RAM(A, V)  (M68K_RAM[((A) ^ 1) & 0xFFFF] = (V))
#define WRITE16RAM(A, V) (*(unsigned short *)&M68K_RAM[(A) & 0xFFFF] = (V))

typedef struct {
  unsigned int cycles;
  unsigned int cycle_end;
} md_m68k_t;
extern md_m68k_t m68k;

void m68k_run(unsigned int cycles);
int m68k_cycles_master(void);
int md_m68k_cycles_left(void);
void m68k_update_irq(unsigned int mask);
void gwenesis_m68k_save_state(void);
void gwenesis_m68k_load_state(void);

#ifndef MD_WAITSKIP
#define MD_WAITSKIP 1
#endif

#endif
