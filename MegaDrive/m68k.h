/* ============================================================================
 *  m68k.h - 2026-12-03 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the 68000 functions the Gwenesis files use,
 *  in place of Musashi's m68k.h. md_m68kcore.c gives them with m68kcore (m68kcore.c / m68kcore.h, MIT);
 *  the bus functions (m68k_read_memory_* / m68k_write_memory_*) are in gwenesis_bus.c.
 *  GPLv3 (part of this sketch, LICENSE).
 * ============================================================================ */
#ifndef M68K__HEADER
#define M68K__HEADER
#ifdef __cplusplus
extern "C" {
#endif

#define M68K_INT_ACK_AUTOVECTOR 0xffffffff
#define M68K_INT_ACK_SPURIOUS   0xfffffffe

typedef enum {
  M68K_REG_D0, M68K_REG_D1, M68K_REG_D2, M68K_REG_D3, M68K_REG_D4, M68K_REG_D5, M68K_REG_D6, M68K_REG_D7,
  M68K_REG_A0, M68K_REG_A1, M68K_REG_A2, M68K_REG_A3, M68K_REG_A4, M68K_REG_A5, M68K_REG_A6, M68K_REG_A7,
  M68K_REG_PC, M68K_REG_SR, M68K_REG_SP, M68K_REG_USP, M68K_REG_ISP, M68K_REG_PPC, M68K_REG_IR
} m68k_register_t;

unsigned int m68k_read_memory_8(unsigned int address);
unsigned int m68k_read_memory_16(unsigned int address);
unsigned int m68k_read_memory_32(unsigned int address);
void m68k_write_memory_8(unsigned int address, unsigned int value);
void m68k_write_memory_16(unsigned int address, unsigned int value);
void m68k_write_memory_32(unsigned int address, unsigned int value);

void m68k_init(void);
void m68k_pulse_reset(void);
void m68k_set_irq(unsigned int int_level);
void m68k_set_int_ack_callback(int (*callback)(int int_level));
unsigned int m68k_get_reg(void *context, m68k_register_t reg);

#ifdef __cplusplus
}
#endif

#include "md_m68k.h"
#endif /* M68K__HEADER */
