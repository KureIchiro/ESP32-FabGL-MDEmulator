/* ============================================================================
 *  md_m68kcore.c - 2026-11-27 MegaDrive for TTGO VGA32: the Mega Drive side of the m68kcore 68000 core
 *  (MD_M68K_CORE 1; the same functions as md_m68k.c + Musashi give the rest of the sketch)
 *   - m68k_run(): Gwenesis runs the 68000 up to a time in master clocks (68000 clock x 7)
 *   - the memory map: ROM and 68000 RAM as pages, everything else through the Gwenesis bus functions
 *   - interrupt level bits added for the H-INT (m68k_update_irq)
 *   - the wait-loop fast-forward (MD_WAITSKIP, the m68kcore branch hook)
 *   - save / load of the CPU state (gwenesis_savestate; the same keys as with Musashi)
 *  GPLv3 (part of this sketch, LICENSE). m68kcore.c / m68kcore.h are under the MIT license.
 * ============================================================================ */
#include "m68k.h"
#if MD_M68K_CORE
#pragma GCC optimize("O3")
#include "m68kcore.h"
#include "m68kcore_config.h"
#include "gwenesis_savestate.h"
#if MD_M68K_STEP >= 2
#define MD_CB_FAST MD_M68K_FAST
#else
#define MD_CB_FAST
#endif

typedef unsigned int uint;
typedef int16_t sint16;
typedef int8_t sint8;

md_m68k_t m68k;
m68kcore_t md_cpu;
extern unsigned char *ROM_DATA, *M68K_RAM;
extern unsigned int md_rom_size;

static int md_running;
static unsigned int md_base;
static int (*md_ack)(int level);

static uint32_t MD_CB_FAST b_rd8(m68kcore_t *c, uint32_t a) { (void)c; return m68k_read_memory_8(a); }
static uint32_t MD_CB_FAST b_rd16(m68kcore_t *c, uint32_t a) { (void)c; return m68k_read_memory_16(a); }
static uint32_t MD_CB_FAST b_rd32(m68kcore_t *c, uint32_t a) { (void)c; return m68k_read_memory_32(a); }
static void MD_CB_FAST b_wr8(m68kcore_t *c, uint32_t a, uint32_t v) { (void)c; m68k_write_memory_8(a, v); }
static void MD_CB_FAST b_wr16(m68kcore_t *c, uint32_t a, uint32_t v) { (void)c; m68k_write_memory_16(a, v); }
static void MD_CB_FAST b_wr32(m68kcore_t *c, uint32_t a, uint32_t v) { (void)c; m68k_write_memory_32(a, v); }
static int MD_CB_FAST b_ack(m68kcore_t *c, int level)
{
  (void)c;
  if (!md_ack) return M68KCORE_AUTOVECTOR;
  const unsigned int v = (unsigned int)md_ack(level);
  if (v == M68K_INT_ACK_AUTOVECTOR) return M68KCORE_AUTOVECTOR;
  if (v == M68K_INT_ACK_SPURIOUS) return M68KCORE_SPURIOUS;
  return (int)v;
}

static void md_map(void)
{
  for (int p = 0; p < 256; p++) { md_cpu.rmap[p] = md_cpu.wmap[p] = md_cpu.fmap[p] = 0; }
  for (unsigned int p = 0; p < 0x80 && (p << 16) < md_rom_size; p++) {
    md_cpu.fmap[p] = ROM_DATA + (p << 16);
    if (((p + 1) << 16) <= md_rom_size) md_cpu.rmap[p] = ROM_DATA + (p << 16);
  }
  for (int p = 0x80; p < 0x100; p++) md_cpu.fmap[p] = M68K_RAM;
  md_cpu.rmap[0xFF] = md_cpu.wmap[0xFF] = M68K_RAM;
}

void m68k_init(void)
{
  m68kcore_init(&md_cpu);
  md_cpu.read8 = b_rd8; md_cpu.read16 = b_rd16; md_cpu.read32 = b_rd32;
  md_cpu.write8 = b_wr8; md_cpu.write16 = b_wr16; md_cpu.write32 = b_wr32;
  md_cpu.int_ack = b_ack;
}
void m68k_set_cpu_type(unsigned int cpu_type) { (void)cpu_type; }
void m68k_pulse_reset(void)
{
  md_map();
  m68kcore_reset(&md_cpu);
}
void m68k_set_int_ack_callback(int (*callback)(int int_level)) { md_ack = callback; }
void m68k_set_irq(unsigned int int_level) { m68kcore_set_irq(&md_cpu, (int)int_level); }
void m68k_update_irq(unsigned int mask) { md_cpu.ipl |= (int)mask; }
unsigned int md_m68k_disp_bytes(void) { return 0; }
void md_m68k_disp_set(void *mem) { (void)mem; }

#if MD_WAITSKIP
static uint ws_slice;
#endif

void MD_M68K_FAST m68k_run(unsigned int cycles)
{
  if (m68k.cycles >= cycles)
    return;
  m68k.cycle_end = cycles;
#if MD_WAITSKIP
  ws_slice++;
#endif
  const int n = (int)((cycles - m68k.cycles + MD_M68K_MCLK - 1) / MD_M68K_MCLK);
  md_base = m68k.cycles;
  md_running = 1;
  const int used = m68kcore_run(&md_cpu, n);
  md_running = 0;
  m68k.cycles = md_base + (unsigned int)used * MD_M68K_MCLK;
}

int m68k_cycles_master(void)
{
  if (md_running)
    return (int)(md_base + (unsigned int)(md_cpu.cycles_given - md_cpu.cycles) * MD_M68K_MCLK);
  return (int)m68k.cycles;
}

int md_m68k_cycles_left(void)
{
  return (int)m68k.cycle_end - m68k_cycles_master();
}

unsigned int m68k_get_reg(void *context, m68k_register_t reg)
{
  (void)context;
  const m68kcore_t *c = &md_cpu;
  switch (reg) {
  case M68K_REG_D0: case M68K_REG_D1: case M68K_REG_D2: case M68K_REG_D3:
  case M68K_REG_D4: case M68K_REG_D5: case M68K_REG_D6: case M68K_REG_D7:
    return c->d[reg - M68K_REG_D0];
  case M68K_REG_A0: case M68K_REG_A1: case M68K_REG_A2: case M68K_REG_A3:
  case M68K_REG_A4: case M68K_REG_A5: case M68K_REG_A6: case M68K_REG_A7:
    return c->a[reg - M68K_REG_A0];
  case M68K_REG_PC: return c->pc;
  case M68K_REG_SR: return m68kcore_get_sr(c);
  case M68K_REG_SP: return c->a[7];
  case M68K_REG_USP: return c->s ? c->usp : c->a[7];
  case M68K_REG_ISP: return c->s ? c->a[7] : c->ssp;
  case M68K_REG_PPC: return c->ppc;
  case M68K_REG_IR: return c->ir;
  default: return 0;
  }
}

#if MD_WAITSKIP
static uint ws_head = 0xFFFFFFFF, ws_br, ws_cyc, ws_iter;
static uint ws_vslice;
static int ws_ok;
static uint ws_areg[8], ws_dreg[8], ws_dmask, ws_chk_dmask;
static uint ws_bad[8];
static int ws_bad_i;

static int ws_code_ok(uint a)
{
  a &= 0xFFFFFF;
  return a < 0x7FFFF0 || (a >> 16) == 0xFF;
}

static int ws_mem(uint addr, int size)
{
  addr &= 0xFFFFFF;
  if (addr < 0x800000) return 0;
  if ((addr >> 16) == 0xFF) return 0;
  if ((addr >> 16) == 0xA0 && (addr & 0xFFFF) + size <= 0x2000) return 0;
  if (addr >= 0xA10000 && addr + size <= 0xA10020) return 0;
  if (addr >= 0xC00004 && addr + size <= 0xC00008 && size <= 2) {
    if (size == 2) return 0x0064;
    return (addr & 1) ? 0x64 : 0x00;
  }
  return -1;
}

typedef struct { int kind; uint val; } ws_ea_t;

static int ws_ea(uint mode, uint reg, int size, uint *pc, ws_ea_t *e)
{
  if (!ws_code_ok(*pc) || !ws_code_ok(*pc + 4)) return 0;
  switch (mode) {
  case 0: e->kind = 0; e->val = reg; return 1;
  case 2: e->kind = 1; e->val = md_cpu.a[reg]; return 1;
  case 5: e->kind = 1; e->val = md_cpu.a[reg] + (uint)(sint16)m68k_read_memory_16(*pc); *pc += 2; return 1;
  case 7:
    switch (reg) {
    case 0: e->kind = 1; e->val = (uint)(sint16)m68k_read_memory_16(*pc); *pc += 2; return 1;
    case 1: e->kind = 1; e->val = (m68k_read_memory_16(*pc) << 16) | m68k_read_memory_16(*pc + 2); *pc += 4; return 1;
    case 2: e->kind = 1; e->val = *pc + (uint)(sint16)m68k_read_memory_16(*pc); *pc += 2; return 1;
    case 4:
      e->kind = 2;
      if (size == 4) { e->val = (m68k_read_memory_16(*pc) << 16) | m68k_read_memory_16(*pc + 2); *pc += 4; }
      else { e->val = m68k_read_memory_16(*pc) & (size == 1 ? 0xFF : 0xFFFF); *pc += 2; }
      return 1;
    }
  }
  return 0;
}

static uint ws_szmask(int size) { return size == 1 ? 0xFF : size == 2 ? 0xFFFF : 0xFFFFFFFF; }

static int __attribute__((noinline)) ws_check(uint head, uint br)
{
  uint modified = 0;
  for (int pass = 0; pass < 2; pass++) {
    const int chk = pass == 1;
    uint written = 0;
    uint taint[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    uint dep = 0;
    uint pc = head;
    for (;;) {
      if (!ws_code_ok(pc)) return 0;
      const uint at = pc;
      const uint op = m68k_read_memory_16(pc); pc += 2;
      ws_ea_t s, im;
      int sz;
      uint t, r;
      if (at == br) {
        if ((op & 0xF000) != 0x6000 || ((op >> 8) & 0xF) == 1 || (op & 0xFF) == 0 || (op & 0xFF) == 0xFF) return 0;
        if (pc + (uint)(sint8)(op & 0xFF) != head) return 0;
        if (((op >> 8) & 0xF) != 0 && dep) return 0;
        break;
      }
      if (at > br) return 0;
#define WS_READ_D(n) do { if (chk && ((modified >> (n)) & 1) && !((written >> (n)) & 1)) return 0; } while (0)
#define WS_SRC(e, size, tv) do { \
        if ((e).kind == 0) { WS_READ_D((e).val); tv = taint[(e).val]; } \
        else if ((e).kind == 1) { int m_ = ws_mem((e).val, size); if (m_ < 0) return 0; tv = (uint)m_; } \
        else tv = 0; } while (0)
      if (op == 0x4E71) continue;
      if ((op & 0xC000) == 0 && (op & 0x3000) && ((op >> 6) & 7) == 0) {
        sz = ((op >> 12) & 3) == 1 ? 1 : ((op >> 12) & 3) == 3 ? 2 : 4;
        if (!ws_ea((op >> 3) & 7, op & 7, sz, &pc, &s)) return 0;
        WS_SRC(s, sz, t);
        r = (op >> 9) & 7;
        modified |= 1u << r; written |= 1u << r;
        taint[r] = (taint[r] & ~ws_szmask(sz)) | (t & ws_szmask(sz));
        dep = t & ws_szmask(sz);
        continue;
      }
      if ((op & 0xFF00) == 0x4A00 && ((op >> 6) & 3) != 3) {
        sz = 1 << ((op >> 6) & 3);
        if (!ws_ea((op >> 3) & 7, op & 7, sz, &pc, &s) || s.kind == 2) return 0;
        WS_SRC(s, sz, t);
        dep = t & ws_szmask(sz);
        continue;
      }
      if ((op & 0xFFC0) == 0x0800 || (op & 0xF1C0) == 0x0100) {
        uint n;
        if ((op & 0xFFC0) == 0x0800) {
          if (!ws_code_ok(pc)) return 0;
          n = m68k_read_memory_16(pc); pc += 2;
        } else {
          r = (op >> 9) & 7;
          if (chk && ((modified >> r) & 1)) return 0;
          n = md_cpu.d[r];
          ws_chk_dmask |= 1u << r;
        }
        if (!ws_ea((op >> 3) & 7, op & 7, 1, &pc, &s) || s.kind == 2) return 0;
        if (s.kind == 0) { WS_READ_D(s.val); dep = taint[s.val] & (1u << (n & 31)); }
        else { int m_ = ws_mem(s.val, 1); if (m_ < 0) return 0; dep = (uint)m_ & (1u << (n & 7)); }
        continue;
      }
      if ((op & 0xFF00) == 0x0C00 && ((op >> 6) & 3) != 3) {
        sz = 1 << ((op >> 6) & 3);
        if (!ws_ea(7, 4, sz, &pc, &im)) return 0;
        if (!ws_ea((op >> 3) & 7, op & 7, sz, &pc, &s) || s.kind == 2) return 0;
        WS_SRC(s, sz, t);
        dep = t & ws_szmask(sz);
        continue;
      }
      if ((op & 0xF100) == 0xB000 && ((op >> 6) & 3) != 3) {
        sz = 1 << ((op >> 6) & 3);
        if (!ws_ea((op >> 3) & 7, op & 7, sz, &pc, &s)) return 0;
        if (s.kind == 1 && ((op >> 3) & 7) == 1) return 0;
        WS_SRC(s, sz, t);
        r = (op >> 9) & 7;
        WS_READ_D(r);
        dep = (t | taint[r]) & ws_szmask(sz);
        continue;
      }
      if ((op & 0xFF38) == 0x0200 && ((op >> 6) & 3) != 3) {
        sz = 1 << ((op >> 6) & 3);
        if (!ws_ea(7, 4, sz, &pc, &im)) return 0;
        r = op & 7;
        if (chk && !((written >> r) & 1)) return 0;
        modified |= 1u << r;
        taint[r] &= im.val | ~ws_szmask(sz);
        dep = taint[r] & ws_szmask(sz);
        continue;
      }
#undef WS_SRC
#undef WS_READ_D
      return 0;
    }
  }
  return 1;
}

void MD_M68K_FAST md_core_waitskip(uint32_t head, uint32_t br)
{
  const uint now = (uint)(md_cpu.cycles_given - md_cpu.cycles);
  if (head != ws_head || br != ws_br) {
    for (int i = 0; i < 8; i++) if (ws_bad[i] == head) return;
    ws_head = head; ws_br = br; ws_cyc = now; ws_iter = 0; ws_ok = 0; ws_vslice = ws_slice;
    return;
  }
  if (ws_vslice != ws_slice) {
    ws_vslice = ws_slice; ws_cyc = now;
    return;
  }
  const uint iter = now - ws_cyc;
  ws_cyc = now;
  if (iter != ws_iter) { ws_iter = iter; return; }
  if (ws_ok) {
    for (int i = 0; i < 8; i++) if (md_cpu.a[i] != ws_areg[i]) ws_ok = 0;
    for (int i = 0; i < 8; i++) if (((ws_dmask >> i) & 1) && md_cpu.d[i] != ws_dreg[i]) ws_ok = 0;
  }
  if (!ws_ok) {
    ws_chk_dmask = 0;
    if (!ws_check(head, br)) { ws_bad[ws_bad_i++ & 7] = head; ws_head = 0xFFFFFFFF; return; }
    ws_ok = 1; ws_dmask = ws_chk_dmask;
    for (int i = 0; i < 8; i++) { ws_areg[i] = md_cpu.a[i]; ws_dreg[i] = md_cpu.d[i]; }
  }
  const uint end = (uint)md_cpu.cycles_given;
  if (iter == 0 || end <= now) return;
  uint k = (end - now) / iter;
  if (k < 2) return;
  k -= 1;
  md_cpu.cycles -= (int32_t)(k * iter);
  ws_cyc += k * iter;
}
#else
void md_core_waitskip(uint32_t head, uint32_t br) { (void)head; (void)br; }
#endif

void gwenesis_m68k_save_state(void)
{
  SaveState *state = saveGwenesisStateOpenForWrite("m68k");
  uint32_t da[16];
  for (int i = 0; i < 8; i++) { da[i] = md_cpu.d[i]; da[8 + i] = md_cpu.a[i]; }
  saveGwenesisStateSetBuffer(state, "REG_D", da, sizeof(da));
  saveGwenesisStateSet(state, "SR", m68kcore_get_sr(&md_cpu));
  saveGwenesisStateSet(state, "REG_PC", md_cpu.pc);
  saveGwenesisStateSet(state, "REG_SP", md_cpu.a[7]);
  saveGwenesisStateSet(state, "REG_USP", md_cpu.s ? md_cpu.usp : md_cpu.a[7]);
  saveGwenesisStateSet(state, "REG_ISP", md_cpu.s ? md_cpu.a[7] : md_cpu.ssp);
  saveGwenesisStateSet(state, "REG_IR", md_cpu.ir);
  saveGwenesisStateSet(state, "m68k_cycle_end", m68k.cycle_end);
  saveGwenesisStateSet(state, "m68k_cycles", m68k.cycles);
  saveGwenesisStateSet(state, "m68k_int_level", (unsigned int)md_cpu.ipl << 8);
  saveGwenesisStateSet(state, "m68k_stopped", md_cpu.stopped);
}

void gwenesis_m68k_load_state(void)
{
  SaveState *state = saveGwenesisStateOpenForRead("m68k");
  uint32_t da[16];
  saveGwenesisStateGetBuffer(state, "REG_D", da, sizeof(da));
  for (int i = 0; i < 8; i++) { md_cpu.d[i] = da[i]; md_cpu.a[i] = da[8 + i]; }
  m68kcore_set_sr(&md_cpu, saveGwenesisStateGet(state, "SR"));
  md_cpu.pc = saveGwenesisStateGet(state, "REG_PC");
  md_cpu.a[7] = saveGwenesisStateGet(state, "REG_SP");
  const uint32_t usp = saveGwenesisStateGet(state, "REG_USP"), isp = saveGwenesisStateGet(state, "REG_ISP");
  if (md_cpu.s) md_cpu.usp = usp; else md_cpu.ssp = isp;
  md_cpu.ir = saveGwenesisStateGet(state, "REG_IR");
  m68k.cycle_end = saveGwenesisStateGet(state, "m68k_cycle_end");
  m68k.cycles = saveGwenesisStateGet(state, "m68k_cycles");
  md_cpu.ipl = (int32_t)(saveGwenesisStateGet(state, "m68k_int_level") >> 8);
  md_cpu.stopped = (uint8_t)saveGwenesisStateGet(state, "m68k_stopped");
  md_cpu.nmi_pending = 0;
}
#endif
