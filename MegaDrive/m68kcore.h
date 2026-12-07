/* ============================================================================
 *  m68kcore.h - Motorola 68000 CPU core for small hosts (ESP32 / FabGL and others)
 *
 *  Copyright (c) 2026 Kure Ichiro
 *  MIT License: Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
 *  associated documentation files (the "Software"), to deal in the Software without restriction, including without
 *  limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the
 *  Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
 *  The above copyright notice and this permission notice shall be included in all copies or substantial portions
 *  of the Software.
 *  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
 *  THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 *  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
 *  CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 *  DEALINGS IN THE SOFTWARE.
 *
 *  Written from the 68000 documentation (Motorola's M68000 family programmer's reference manual and user's
 *  manual). The results (flags, including the undefined ones, and the clock counts) follow Musashi by Karl
 *  Stenerud (MIT), used as the reference in the tests; the list of valid opcodes and their base clocks come from
 *  Musashi's opcode table. No Musashi code is used.
 *
 *  Made for small hosts: one interpreter loop with the program counter (a host pointer), the cycle counter and
 *  the opcode in local variables, dispatch through a two-level table of label offsets (computed goto), memory
 *  through 64 KB page pointers (a NULL page goes to the callbacks).
 *
 *  Memory pages: a non-NULL page points to 64 KB of host memory in "word order": the 16-bit word at an even
 *  68000 address A is the host uint16_t at page + (A & 0xFFFF) (so the byte at A is at page + ((A ^ 1) & 0xFFFF)).
 *  Code runs from pages that are mapped for reading (rmap); reads and writes of other pages call the callbacks.
 *
 *  Use:
 *    m68kcore_init(&c); set c.rmap[] / c.wmap[] and the callbacks; m68kcore_reset(&c);
 *    used = m68kcore_run(&c, cycles);   runs instructions until the cycles are used (returns the cycles used)
 *    m68kcore_set_irq(&c, level);       the interrupt level input (0-7). Checked when m68kcore_run starts and
 *                                       when the program changes the status register (as Musashi does)
 *  Inside a callback c->cycles holds the cycles left; a callback may lower it (0 ends m68kcore_run after the
 *  current instruction). The host must be little endian (ESP32, x86, ARM).
 * ============================================================================ */
#ifndef M68KCORE_H
#define M68KCORE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define M68KCORE_AUTOVECTOR  -1
#define M68KCORE_SPURIOUS    -2

typedef struct m68kcore m68kcore_t;
struct m68kcore {
  uint32_t d[8];
  uint32_t a[8];
  uint32_t usp, ssp;
  uint32_t pc;
  uint32_t ppc;
  uint32_t ir;
  uint32_t s;
  uint32_t t1;
  uint32_t int_mask;
  uint32_t fx, fn, fz, fv, fc;
  int32_t cycles;
  int32_t cycles_given;
  int32_t ipl;
  uint8_t nmi_pending;
  uint8_t stopped;
  uint8_t halted;
  uint8_t pad_;
  int32_t reset_cycles;
  uint8_t *rmap[256];
  uint8_t *wmap[256];
  uint8_t *fmap[256];
  uint32_t (*read8)(m68kcore_t *c, uint32_t addr);
  uint32_t (*read16)(m68kcore_t *c, uint32_t addr);
  uint32_t (*read32)(m68kcore_t *c, uint32_t addr);
  void (*write8)(m68kcore_t *c, uint32_t addr, uint32_t value);
  void (*write16)(m68kcore_t *c, uint32_t addr, uint32_t value);
  void (*write32)(m68kcore_t *c, uint32_t addr, uint32_t value);
  int (*int_ack)(m68kcore_t *c, int level);
  void (*reset_out)(m68kcore_t *c);
  void *user;
};

void m68kcore_init(m68kcore_t *c);
void m68kcore_reset(m68kcore_t *c);
int m68kcore_run(m68kcore_t *c, int cycles);
void m68kcore_set_irq(m68kcore_t *c, int level);
uint32_t m68kcore_get_sr(const m68kcore_t *c);
void m68kcore_set_sr(m68kcore_t *c, uint32_t sr);
void m68kcore_end_run(m68kcore_t *c);
static inline int m68kcore_cycles_run(const m68kcore_t *c) { return c->cycles_given - c->cycles; }

#ifdef __cplusplus
}
#endif

#endif
