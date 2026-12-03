/*
Gwenesis : Genesis & megadrive Emulator.

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.
This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
You should have received a copy of the GNU General Public License along with
this program. If not, see <http://www.gnu.org/licenses/>.

__author__ = "bzhxx"
__contact__ = "https://github.com/bzhxx"
__license__ = "GPLv3"

*/
#pragma GCC optimize("O3")
#if defined(__GNUC__) && defined(ARDUINO)
#pragma GCC optimize("jump-tables")
#endif
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "m68k.h"
#include "gwenesis_vdp.h"
#include "gwenesis_io.h"
#include "gwenesis_bus.h"
#include "gwenesis_savestate.h"

//#include <assert.h>

#if GNW_TARGET_MARIO !=0 || GNW_TARGET_ZELDA!=0
  #pragma GCC optimize("Ofast")
#endif

#if GNW_TARGET_MARIO != 0 | GNW_TARGET_ZELDA != 0

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
#include "stm32h7b0xx.h"
extern unsigned char* VRAM;

#else

#include <stdint.h>
extern unsigned char *VRAM;

#endif

extern unsigned short CRAM[];            // CRAM - Palettes
extern unsigned char SAT_CACHE[]__attribute__((aligned(4)));        // Sprite cache
extern unsigned char gwenesis_vdp_regs[]; // Registers

extern unsigned short CRAM565[];    // CRAM - Palettes

extern unsigned short VSRAM[];        // VSRAM - Scrolling

// Define screen buffers: original and scaled for host RGB
unsigned char *screen, *scaled_screen;

// Define screen buffers for embedded 565 format
static uint8_t *screen_buffer_line=0;
static uint8_t *screen_buffer=0;

    // Overflow is the maximum size we can draw outside to avoid
    // wasting time and code in clipping. The maximum object is a 4x4 sprite,
    // so 32 pixels (on both side) is enough.

enum { PIX_OVERFLOW = 32 };

/* ----------------------------------------------------------------------------
 * 2026-11-13 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the line can be drawn on the other CPU core.
 * gwenesis_vdp_render_capture(line) copies what the line depends on and what the 68000 changes most
 * often in the middle of a frame (the registers, VSRAM, the colours as VGA pixels, the horizontal scroll
 * of the line) into md_ls; gwenesis_vdp_render_line(line) draws from md_ls. Called one after the other
 * the picture is the same as before. When the sketch lets the other core draw while the 68000 goes on
 * with the next line, VRAM and the sprite table are read as they are at that moment (a change made
 * during the next line can show one line early).
 * Below, gwenesis_vdp_regs and VSRAM mean the copy (see MD_LS_ON / MD_LS_OFF).
 * 2026-11-18: the copies are kept in a ring of entries (MD_RENDER_RING in the sketch), so the sketch can let
 * the emulation run up to that many lines ahead of the drawing; md_cur is the entry being drawn.
 * -------------------------------------------------------------------------- */
typedef struct {
  uint8_t regs[REG_SIZE];
  uint16_t vsram[VSRAM_MAX_SIZE];
  uint8_t pix[64];
  uint16_t hscroll_a, hscroll_b;
  int line;
} md_line_state_t;
static md_line_state_t md_ring0;
static md_line_state_t *md_ring = &md_ring0;

/* 2026-12-01 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the working state of the line drawing is kept per drawing
 * context, so that two CPU cores can draw lines at the same time (MD_RENDER_SHARE in the sketch: context 0 = the core
 * of loop(), 1 = the emulation core). Each drawing function gets its context R; the names the drawing code uses (the
 * line buffers, the values worked out from registers 3/12/16/17, the sprite list, the line state being drawn) are
 * macros for the fields of R. Shared by the contexts: VRAM, SAT_CACHE, planeb_lut (made before any line is drawn) and
 * sprite_overflow (a line reads it for the sprite masking of the line before: with two cores drawing, that line may
 * still be being drawn on the other core; it only matters for a sprite at X = 0 right after a sprite overflow).
 * 2026-11-18: the line buffers are 4-byte aligned (MD_OUT_WORD reads 4 dots at a time) */
typedef struct {
  md_line_state_t *x_cur;
  uint8_t x_rb[SCREEN_WIDTH + PIX_OVERFLOW*2] __attribute__((aligned(4)));
  uint8_t x_sb[SCREEN_WIDTH + PIX_OVERFLOW*2] __attribute__((aligned(4)));
  int x_base_w, x_PlanA_firstcol, x_PlanA_lastcol, x_Window_firstcol, x_Window_lastcol;
  uint16_t x_ntwidth_x2, x_ntw_mask, x_nth_mask;
  uint8_t x_cfg_r3, x_cfg_r12, x_cfg_r16, x_cfg_r17;
  uint32_t x_spr_gen;
  int x_spr_size, x_spr_n;
  int16_t x_spr_y0[80];
  uint8_t x_spr_sh[80], x_spr_idx[80];
} md_rctx_t;
#define MD_RCTX_INIT { .x_cur = &md_ring0, .x_cfg_r3 = 0xFF, .x_cfg_r12 = 0xFF, .x_cfg_r16 = 0xFF, .x_cfg_r17 = 0xFF, \
                       .x_spr_size = -1 }
static md_rctx_t md_rctx[2] = { MD_RCTX_INIT, MD_RCTX_INIT };
#define md_cur          (R->x_cur)
#define render_buffer   (R->x_rb)
#define sprite_buffer   (R->x_sb)
#define base_w          (R->x_base_w)
#define PlanA_firstcol  (R->x_PlanA_firstcol)
#define PlanA_lastcol   (R->x_PlanA_lastcol)
#define Window_firstcol (R->x_Window_firstcol)
#define Window_lastcol  (R->x_Window_lastcol)
#define ntwidth_x2      (R->x_ntwidth_x2)
#define ntw_mask        (R->x_ntw_mask)
#define nth_mask        (R->x_nth_mask)
#define cfg_r3          (R->x_cfg_r3)
#define cfg_r12         (R->x_cfg_r12)
#define cfg_r16         (R->x_cfg_r16)
#define cfg_r17         (R->x_cfg_r17)
#define spr_gen         (R->x_spr_gen)
#define spr_size        (R->x_spr_size)
#define spr_n           (R->x_spr_n)
#define spr_y0          (R->x_spr_y0)
#define spr_sh          (R->x_spr_sh)
#define spr_idx         (R->x_spr_idx)

/* 2026-11-18 (GPLv3 section 5a) MegaDrive for TTGO VGA32: MD_OUT_WORD 1 = the conversion of the line to VGA
   pixels (end of gwenesis_vdp_render_line) reads the line buffer 4 dots per 32-bit load instead of one byte at a
   time (the same picture). 0 = as before */
#ifndef MD_OUT_WORD
#define MD_OUT_WORD 1
#endif

// Define VIDEO MODE
static int mode_h40;
int mode_pal;

// Define screen W/H
int screen_width;
int screen_height;

int gwenesis_H32upscaler;

int sprite_overflow;
bool sprite_collision;


// 16 bits access to VRAM
// #define FETCH16VRAM(A)  ({size_t addr = (A); (VRAM[addr+1]) | (VRAM[addr] << 8);})
#define FETCH16VRAM(A)  ( (VRAM[(A)+1]) | (VRAM[(A)] << 8) )
#define VDP_GFX_DISABLE_LOGGING 1

#if !VDP_GFX_DISABLE_LOGGING
#include <stdarg.h>
void vdpg_log(const char *subs, const char *fmt, ...) {
  extern int frame_counter;
  extern int scan_line;

  va_list va;

  printf("%06d:%03d :[%s] vc:%03x hc:%03x", frame_counter, scan_line, subs,gwenesis_vdp_vcounter(),gwenesis_vdp_hcounter());

  va_start(va, fmt);
  vfprintf(stdout, fmt, va);
  va_end(va);
  printf("\n");
}
#else
	#define vdpg_log(...)  do {} while(0)
#endif
/******************************************************************************
 *
 *  set screen buffers in which the rendering occurs
 *  Set original and scaled screen buffer for host
 *
 ******************************************************************************/
//host
void gwenesis_vdp_set_buffers(unsigned char *screen_buffer, unsigned char *scaled_buffer)
{
    screen = screen_buffer;
    scaled_screen = scaled_buffer;
}
//embedded
void gwenesis_vdp_set_buffer(unsigned short *ptr_screen_buffer)
{
    screen_buffer_line = ptr_screen_buffer;
    screen_buffer = ptr_screen_buffer;
}

/******************************************************************************
 *
 *  Draw  Sprite character /8pixels in row
 *  without checking overdraw for pixels collision detection
 *  with Horizontal flip variation
 *  for Shadow/highlight :
 *    draw in fresh line buffer using draw_pattern_xxfliph_sprite(..)
 *  otherwise:
 *   draw over dirty planes using draw_pattern_xxfliph_sprite_over_planes(..)
 *
 ******************************************************************************/

#define gwenesis_vdp_regs md_cur->regs
#define VSRAM md_cur->vsram

 #define PIX0(P) ( ((P) & 0x000000F0 ) >>   4 )
 #define PIX1(P) ( ((P) & 0x0000000F ) >>   0 )
 #define PIX2(P) ( ((P) & 0x0000F000 ) >>  12 )
 #define PIX3(P) ( ((P) & 0x00000F00 ) >>   8 )
 #define PIX4(P) ( ((P) & 0x00F00000 ) >>  20 )
 #define PIX5(P) ( ((P) & 0x000F0000 ) >>  16 )
 #define PIX6(P) ( ((P) & 0xF0000000 ) >>  28 )
 #define PIX7(P) ( ((P) & 0x0F000000 ) >>  24 )

/* 2026-11-13 (GPLv3 section 5a) MegaDrive for TTGO VGA32: plane B takes two pixels per table lookup.
 * planeb_lut[a][b] = the line buffer values of the two pixels of pattern byte b (bits 7-4: left, 3-0: right; low byte
 * = left) for a = name >> 13 (palette and priority), 0 where the pixel is transparent (4KB of internal RAM).
 * The transparent pixels get the background colour (register 7) at the end, when the line is turned into VGA pixels:
 * a value whose colour number is 0 can only come from the background. The table is used while bits 7-6 of register 7
 * are 0 (they are not colour bits); otherwise plane B is drawn as before. MD_PLANEB_LUT 0 = as before. */
#ifndef MD_PLANEB_LUT
#define MD_PLANEB_LUT 1
#endif
#if MD_PLANEB_LUT
static uint16_t planeb_lut[8][256];
static uint8_t planeb_lut_ready = 0;

static void planeb_lut_build(void)
{
  for (int a = 0; a < 8; a++) {
    const unsigned attrs = ((a & 3) << 4) | ((a & 4) << 5);
    for (int b = 0; b < 256; b++) {
      const unsigned hi = b >> 4, lo = b & 15;
      planeb_lut[a][b] = (uint16_t)((hi ? attrs | hi : 0) | ((lo ? attrs | lo : 0) << 8));
    }
  }
  planeb_lut_ready = 1;
}
#endif

static inline __attribute__((always_inline))
void draw_pattern_nofliph_sprite(uint8_t *scr, uint32_t p, uint8_t attrs)
{
  if (p == 0) return;

  /*  not transparent pixel to write AND not already a sprite*/
  if (((PIX0(p))) && ((scr[0] & PIXATTR_SPRITE) == 0)) scr[0] = attrs | (PIX0(p));
  if (((PIX1(p))) && ((scr[1] & PIXATTR_SPRITE) == 0)) scr[1] = attrs | (PIX1(p));
  if (((PIX2(p))) && ((scr[2] & PIXATTR_SPRITE) == 0)) scr[2] = attrs | (PIX2(p));
  if (((PIX3(p))) && ((scr[3] & PIXATTR_SPRITE) == 0)) scr[3] = attrs | (PIX3(p));
  if (((PIX4(p))) && ((scr[4] & PIXATTR_SPRITE) == 0)) scr[4] = attrs | (PIX4(p));
  if (((PIX5(p))) && ((scr[5] & PIXATTR_SPRITE) == 0)) scr[5] = attrs | (PIX5(p));
  if (((PIX6(p))) && ((scr[6] & PIXATTR_SPRITE) == 0)) scr[6] = attrs | (PIX6(p));
  if (((PIX7(p))) && ((scr[7] & PIXATTR_SPRITE) == 0)) scr[7] = attrs | (PIX7(p));
}

static inline __attribute__((always_inline))
void draw_pattern_fliph_sprite(uint8_t *scr, uint32_t p, uint8_t attrs)
{
  if (p == 0) return;

  /*  not transparent pixel to write AND not already a sprite*/
  if (((PIX7(p))) && ((scr[0] & PIXATTR_SPRITE) == 0)) scr[0] = attrs | (PIX7(p));
  if (((PIX6(p))) && ((scr[1] & PIXATTR_SPRITE) == 0)) scr[1] = attrs | (PIX6(p));
  if (((PIX5(p))) && ((scr[2] & PIXATTR_SPRITE) == 0)) scr[2] = attrs | (PIX5(p));
  if (((PIX4(p))) && ((scr[3] & PIXATTR_SPRITE) == 0)) scr[3] = attrs | (PIX4(p));
  if (((PIX3(p))) && ((scr[4] & PIXATTR_SPRITE) == 0)) scr[4] = attrs | (PIX3(p));
  if (((PIX2(p))) && ((scr[5] & PIXATTR_SPRITE) == 0)) scr[5] = attrs | (PIX2(p));
  if (((PIX1(p))) && ((scr[6] & PIXATTR_SPRITE) == 0)) scr[6] = attrs | (PIX1(p));
  if (((PIX0(p))) && ((scr[7] & PIXATTR_SPRITE) == 0)) scr[7] = attrs | (PIX0(p));

}

static inline __attribute__((always_inline))
void draw_pattern_nofliph_sprite_over_planes(uint8_t *scr, uint32_t p, uint8_t attrs)
{
  if (p == 0) return; 

  /* High priority */
  if (attrs & PIXATTR_HIPRI) {

  /*  not transparent pixel to write AND not already a sprite*/
  if (((PIX0(p))) && ((scr[0] & PIXATTR_SPRITE) == 0)) scr[0] = attrs | (PIX0(p));
  if (((PIX1(p))) && ((scr[1] & PIXATTR_SPRITE) == 0)) scr[1] = attrs | (PIX1(p));
  if (((PIX2(p))) && ((scr[2] & PIXATTR_SPRITE) == 0)) scr[2] = attrs | (PIX2(p));
  if (((PIX3(p))) && ((scr[3] & PIXATTR_SPRITE) == 0)) scr[3] = attrs | (PIX3(p));
  if (((PIX4(p))) && ((scr[4] & PIXATTR_SPRITE) == 0)) scr[4] = attrs | (PIX4(p));
  if (((PIX5(p))) && ((scr[5] & PIXATTR_SPRITE) == 0)) scr[5] = attrs | (PIX5(p));
  if (((PIX6(p))) && ((scr[6] & PIXATTR_SPRITE) == 0)) scr[6] = attrs | (PIX6(p));
  if (((PIX7(p))) && ((scr[7] & PIXATTR_SPRITE) == 0)) scr[7] = attrs | (PIX7(p));

  }
  /* Low priority */
  else {

  /*  not transparent pixel to write AND not already a sprite or higher priority*/
  if (((PIX0(p))) && ((scr[0] & PIXATTR_SPRITE_HIPRI) == 0)) scr[0] = attrs | (PIX0(p));
  if (((PIX1(p))) && ((scr[1] & PIXATTR_SPRITE_HIPRI) == 0)) scr[1] = attrs | (PIX1(p));
  if (((PIX2(p))) && ((scr[2] & PIXATTR_SPRITE_HIPRI) == 0)) scr[2] = attrs | (PIX2(p));
  if (((PIX3(p))) && ((scr[3] & PIXATTR_SPRITE_HIPRI) == 0)) scr[3] = attrs | (PIX3(p));
  if (((PIX4(p))) && ((scr[4] & PIXATTR_SPRITE_HIPRI) == 0)) scr[4] = attrs | (PIX4(p));
  if (((PIX5(p))) && ((scr[5] & PIXATTR_SPRITE_HIPRI) == 0)) scr[5] = attrs | (PIX5(p));
  if (((PIX6(p))) && ((scr[6] & PIXATTR_SPRITE_HIPRI) == 0)) scr[6] = attrs | (PIX6(p));
  if (((PIX7(p))) && ((scr[7] & PIXATTR_SPRITE_HIPRI) == 0)) scr[7] = attrs | (PIX7(p));
  
  }
}

static inline __attribute__((always_inline))
void draw_pattern_fliph_sprite_over_planes(uint8_t *scr, uint32_t p, uint8_t attrs)
{
  if (p == 0) return;

  /* High priority */
  if (attrs & PIXATTR_HIPRI) {

  /*  not transparent pixel to write AND not already a sprite*/
  if (((PIX7(p))) && ((scr[0] & PIXATTR_SPRITE) == 0)) scr[0] = attrs | (PIX7(p));
  if (((PIX6(p))) && ((scr[1] & PIXATTR_SPRITE) == 0)) scr[1] = attrs | (PIX6(p));
  if (((PIX5(p))) && ((scr[2] & PIXATTR_SPRITE) == 0)) scr[2] = attrs | (PIX5(p));
  if (((PIX4(p))) && ((scr[3] & PIXATTR_SPRITE) == 0)) scr[3] = attrs | (PIX4(p));
  if (((PIX3(p))) && ((scr[4] & PIXATTR_SPRITE) == 0)) scr[4] = attrs | (PIX3(p));
  if (((PIX2(p))) && ((scr[5] & PIXATTR_SPRITE) == 0)) scr[5] = attrs | (PIX2(p));
  if (((PIX1(p))) && ((scr[6] & PIXATTR_SPRITE) == 0)) scr[6] = attrs | (PIX1(p));
  if (((PIX0(p))) && ((scr[7] & PIXATTR_SPRITE) == 0)) scr[7] = attrs | (PIX0(p));

  }
  /* Low priority */
  else {

  /*  not transparent pixel to write AND not already a sprite or higher priority*/
  if (((PIX7(p))) && ((scr[0] & PIXATTR_SPRITE_HIPRI) == 0)) scr[0] = attrs | (PIX7(p));
  if (((PIX6(p))) && ((scr[1] & PIXATTR_SPRITE_HIPRI) == 0)) scr[1] = attrs | (PIX6(p));
  if (((PIX5(p))) && ((scr[2] & PIXATTR_SPRITE_HIPRI) == 0)) scr[2] = attrs | (PIX5(p));
  if (((PIX4(p))) && ((scr[3] & PIXATTR_SPRITE_HIPRI) == 0)) scr[3] = attrs | (PIX4(p));
  if (((PIX3(p))) && ((scr[4] & PIXATTR_SPRITE_HIPRI) == 0)) scr[4] = attrs | (PIX3(p));
  if (((PIX2(p))) && ((scr[5] & PIXATTR_SPRITE_HIPRI) == 0)) scr[5] = attrs | (PIX2(p));
  if (((PIX1(p))) && ((scr[6] & PIXATTR_SPRITE_HIPRI) == 0)) scr[6] = attrs | (PIX1(p));
  if (((PIX0(p))) && ((scr[7] & PIXATTR_SPRITE_HIPRI) == 0)) scr[7] = attrs | (PIX0(p));
  
  }

}

/******************************************************************************
 *
 *  Draw  characters/8pixels in row
 *  without checking overdraw for pixels collision detection
 *  with Horizontal flip variation for plane A & B
 *
 ******************************************************************************/


static inline __attribute__((always_inline)) void
draw_pattern_nofliph_planeB(md_rctx_t *R, uint8_t *scr, uint32_t p, uint8_t attrs) {

  const uint8_t back = gwenesis_vdp_regs[7];

  if (p == 0) {

    scr[0] = back;
    scr[1] = back;
    scr[2] = back;
    scr[3] = back;
    scr[4] = back;
    scr[5] = back;
    scr[6] = back;
    scr[7] = back;

    return;
  }

  scr[0] = PIX0(p) ? attrs | (PIX0(p)) : back;
  scr[1] = PIX1(p) ? attrs | (PIX1(p)) : back;
  scr[2] = PIX2(p) ? attrs | (PIX2(p)) : back;
  scr[3] = PIX3(p) ? attrs | (PIX3(p)) : back;
  scr[4] = PIX4(p) ? attrs | (PIX4(p)) : back;
  scr[5] = PIX5(p) ? attrs | (PIX5(p)) : back;
  scr[6] = PIX6(p) ? attrs | (PIX6(p)) : back;
  scr[7] = PIX7(p) ? attrs | (PIX7(p)) : back;
}

static inline __attribute__((always_inline)) void
draw_pattern_fliph_planeB(md_rctx_t *R, uint8_t *scr, uint32_t p, uint8_t attrs) {

  const uint8_t back = gwenesis_vdp_regs[7];
  if (p == 0) {

    scr[0] = back;
    scr[1] = back;
    scr[2] = back;
    scr[3] = back;
    scr[4] = back;
    scr[5] = back;
    scr[6] = back;
    scr[7] = back;

    return;
  }

  scr[0] = PIX7(p) ? attrs | (PIX7(p)) : back;
  scr[1] = PIX6(p) ? attrs | (PIX6(p)) : back;
  scr[2] = PIX5(p) ? attrs | (PIX5(p)) : back;
  scr[3] = PIX4(p) ? attrs | (PIX4(p)) : back;
  scr[4] = PIX3(p) ? attrs | (PIX3(p)) : back;
  scr[5] = PIX2(p) ? attrs | (PIX2(p)) : back;
  scr[6] = PIX1(p) ? attrs | (PIX1(p)) : back;
  scr[7] = PIX0(p) ? attrs | (PIX0(p)) : back;


}

static inline __attribute__((always_inline)) void
draw_pattern_nofliph_planeAoverB(uint8_t *scr, uint32_t p, uint8_t attrs) {

  if (p == 0) return;

  if (attrs & PIXATTR_HIPRI) {

    if (PIX0(p)) scr[0] = attrs | (PIX0(p));
    if (PIX1(p)) scr[1] = attrs | (PIX1(p));
    if (PIX2(p)) scr[2] = attrs | (PIX2(p));
    if (PIX3(p)) scr[3] = attrs | (PIX3(p));
    if (PIX4(p)) scr[4] = attrs | (PIX4(p));
    if (PIX5(p)) scr[5] = attrs | (PIX5(p));
    if (PIX6(p)) scr[6] = attrs | (PIX6(p));
    if (PIX7(p)) scr[7] = attrs | (PIX7(p));

  } else {

    if (PIX0(p) && ((scr[0] & PIXATTR_HIPRI) == 0)) scr[0] = attrs | (PIX0(p));
    if (PIX1(p) && ((scr[1] & PIXATTR_HIPRI) == 0)) scr[1] = attrs | (PIX1(p));
    if (PIX2(p) && ((scr[2] & PIXATTR_HIPRI) == 0)) scr[2] = attrs | (PIX2(p));
    if (PIX3(p) && ((scr[3] & PIXATTR_HIPRI) == 0)) scr[3] = attrs | (PIX3(p));
    if (PIX4(p) && ((scr[4] & PIXATTR_HIPRI) == 0)) scr[4] = attrs | (PIX4(p));
    if (PIX5(p) && ((scr[5] & PIXATTR_HIPRI) == 0)) scr[5] = attrs | (PIX5(p));
    if (PIX6(p) && ((scr[6] & PIXATTR_HIPRI) == 0)) scr[6] = attrs | (PIX6(p));
    if (PIX7(p) && ((scr[7] & PIXATTR_HIPRI) == 0)) scr[7] = attrs | (PIX7(p));

  }
}

static inline __attribute__((always_inline)) void
draw_pattern_fliph_planeAoverB(uint8_t *scr, uint32_t p, uint8_t attrs) {

    if (p == 0) return;

    if (attrs & PIXATTR_HIPRI) {

    if (PIX7(p)) scr[0] = attrs | (PIX7(p));
    if (PIX6(p)) scr[1] = attrs | (PIX6(p));
    if (PIX5(p)) scr[2] = attrs | (PIX5(p));
    if (PIX4(p)) scr[3] = attrs | (PIX4(p));
    if (PIX3(p)) scr[4] = attrs | (PIX3(p));
    if (PIX2(p)) scr[5] = attrs | (PIX2(p));
    if (PIX1(p)) scr[6] = attrs | (PIX1(p));
    if (PIX0(p)) scr[7] = attrs | (PIX0(p));

  } else {

    if (PIX7(p) && ((scr[0] & PIXATTR_HIPRI) == 0)) scr[0] = attrs | (PIX7(p));
    if (PIX6(p) && ((scr[1] & PIXATTR_HIPRI) == 0)) scr[1] = attrs | (PIX6(p));
    if (PIX5(p) && ((scr[2] & PIXATTR_HIPRI) == 0)) scr[2] = attrs | (PIX5(p));
    if (PIX4(p) && ((scr[3] & PIXATTR_HIPRI) == 0)) scr[3] = attrs | (PIX4(p));
    if (PIX3(p) && ((scr[4] & PIXATTR_HIPRI) == 0)) scr[4] = attrs | (PIX3(p));
    if (PIX2(p) && ((scr[5] & PIXATTR_HIPRI) == 0)) scr[5] = attrs | (PIX2(p));
    if (PIX1(p) && ((scr[6] & PIXATTR_HIPRI) == 0)) scr[6] = attrs | (PIX1(p));
    if (PIX0(p) && ((scr[7] & PIXATTR_HIPRI) == 0)) scr[7] = attrs | (PIX0(p));

  }

}

/******************************************************************************
 *
 *  Draw  characters/8pixels in row
 *  with/without checking overdraw for pixels collision detection
 *  used for sprites and planes drawing
 *
 ******************************************************************************/
static inline __attribute__((always_inline))
void draw_pattern_sprite(uint8_t *scr, uint16_t name, int paty) {

  // uint16_t pat_addr = name << 5; //name * 32;
  // uint8_t pat_palette = BITS(name, 13, 2);
  // //unsigned int is_pat_pri = name & 0x8000;
  // uint8_t *pattern = VRAM + pat_addr;
 // uint8_t attrs = (pat_palette << 4) | ((name & 0x8000) ? PIXATTR_SPRITE_HIPRI : PIXATTR_SPRITE);
  uint8_t attrs = ( (name & 0x6000 ) >> 9 ) + ((name & 0x8000) >> 8) + PIXATTR_SPRITE;

  unsigned int  pattern;

  // Vertical flip ?
  // if (name & 0x1000)
  //   pattern += (7 - paty) * 4;
  // else
  //   pattern += paty * 4;

  // unsigned int  pattern;

  // Vertical flip ?
  if (name & 0x1000)
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + ((7 - paty) * 4)); //) pat_addr;
  else
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + (paty * 4));

  // Horizontal flip ?
  if (name & 0x0800)
    draw_pattern_fliph_sprite(scr, pattern, attrs);
  else
    draw_pattern_nofliph_sprite(scr, pattern, attrs);
}

static inline __attribute__((always_inline))
void draw_pattern_sprite_over_planes(uint8_t *scr, uint16_t name, int paty) {

  // uint16_t pat_addr = name << 5 ; //* 32;
  // int pat_palette = BITS(name, 13, 2);
  // int is_pat_pri = name & 0x8000;
  // uint8_t *pattern = VRAM + pat_addr;
  // uint8_t attrs = (pat_palette << 4) | (is_pat_pri ? PIXATTR_SPRITE_HIPRI : PIXATTR_SPRITE);

  // Vertical flip ?
  // if (name & 0x1000)
  //   pattern += (7 - paty) * 4;
  // else
  //   pattern += paty * 4;

  //uint8_t attrs = ( (name & 0x6000 ) >> 9 ) | ((name & 0x8000) ? PIXATTR_SPRITE_HIPRI : PIXATTR_SPRITE);
  uint8_t attrs = ( (name & 0x6000 ) >> 9 ) + ((name & 0x8000) >> 8) + PIXATTR_SPRITE;
  //uint8_t attrs = ( (name >>9) & 0x70 ) | PIXATTR_SPRITE;

  unsigned int  pattern;

  // Vertical flip ?
  if (name & 0x1000)
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + ((7 - paty) * 4)); //) pat_addr;
  else
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + (paty * 4));

  // Horizontal flip ?
  if (name & 0x0800)
    draw_pattern_fliph_sprite_over_planes (scr, pattern, attrs);
  else
    draw_pattern_nofliph_sprite_over_planes (scr, pattern, attrs);
}

static inline __attribute__((always_inline))
void draw_pattern_planeB(md_rctx_t *R, uint8_t *scr, uint16_t name, int paty) {
 // uint16_t pat_addr = name  << 5; // * 32;
 // uint8_t pat_palette = BITS(name, 13, 2);
 // unsigned int is_pat_pri = name & 0x8000;
  //uint8_t *pattern = VRAM + pat_addr;

  uint8_t attrs = ( (name & 0x6000 ) >> 9 ) + ((name & 0x8000) >> 8);

  unsigned int  pattern;

  // Vertical flip ?
  if (name & 0x1000)
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + ((7 - paty) * 4)); //) pat_addr;
  else
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + (paty * 4));

#if MD_PLANEB_LUT
  if ((gwenesis_vdp_regs[7] & 0xC0) == 0) {
    if (pattern == 0) {
      scr[0] = 0; scr[1] = 0; scr[2] = 0; scr[3] = 0; scr[4] = 0; scr[5] = 0; scr[6] = 0; scr[7] = 0;
      return;
    }
    const uint16_t *lut = planeb_lut[name >> 13];
    unsigned int e;
    if (name & 0x0800) {
      e = lut[pattern >> 24];          scr[0] = e >> 8; scr[1] = e;
      e = lut[(pattern >> 16) & 0xFF]; scr[2] = e >> 8; scr[3] = e;
      e = lut[(pattern >> 8) & 0xFF];  scr[4] = e >> 8; scr[5] = e;
      e = lut[pattern & 0xFF];         scr[6] = e >> 8; scr[7] = e;
    } else {
      e = lut[pattern & 0xFF];         scr[0] = e; scr[1] = e >> 8;
      e = lut[(pattern >> 8) & 0xFF];  scr[2] = e; scr[3] = e >> 8;
      e = lut[(pattern >> 16) & 0xFF]; scr[4] = e; scr[5] = e >> 8;
      e = lut[pattern >> 24];          scr[6] = e; scr[7] = e >> 8;
    }
    return;
  }
#endif

//  if ((*(unsigned int *)pattern) == 0 ) return;
 // uint8_t *pattern = VRAM + ((name << 5) & 0xFFFF); //) pat_addr;
  //uint32_t pattern = VRAM[(name & 0x07FF) << 5]; //) pat_addr;

  // Horizontal flip ?
  if (name & 0x0800)
    draw_pattern_fliph_planeB(R, scr, pattern, attrs);

  else
    draw_pattern_nofliph_planeB(R, scr, pattern, attrs);

}

static inline __attribute__((always_inline))
void draw_pattern_planeA(uint8_t *scr, uint16_t name, int paty) {
  // uint16_t pat_addr = name << 5; //* 32;
  // uint8_t pat_palette = BITS(name, 13, 2);
  // unsigned int is_pat_pri = name & 0x8000;
  // uint8_t *pattern = VRAM + pat_addr;

    uint8_t attrs = ( (name & 0x6000 ) >> 9 ) + ((name & 0x8000) >> 8);




  unsigned int  pattern;

  // Vertical flip ?
  // if (name & 0x1000)
  //   pattern += (7 - paty) * 4;
  // else
  //   pattern += paty * 4;

  // Vertical flip ?
  if (name & 0x1000)
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + ((7 - paty) * 4)); //) pat_addr;
  else
    pattern = *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + (paty * 4));

  // Horizontal flip ?
  if (name & 0x0800)
    draw_pattern_fliph_planeAoverB(scr, pattern, attrs);

  else
    draw_pattern_nofliph_planeAoverB(scr, pattern, attrs);

}


/* 2026-11-19 (GPLv3 section 5a) MegaDrive for TTGO VGA32: faster plane drawing, the same picture.
 * - plane B: the per-tile check of register 7 and, without column scrolling, the row of the name table are worked
 *   out once per line
 * - plane A and the window: two pixels per lookup of planeb_lut (the line buffer value, 0 = transparent) and the
 *   pattern bytes that are all transparent are skipped; the rest is the same test as before (a low priority pixel
 *   is not drawn over a high priority one) */
static inline __attribute__((always_inline))
uint32_t md_pattern_row(uint16_t name, int paty)
{
  if (name & 0x1000)
    return *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + ((7 - paty) * 4));
  return *(unsigned int *)(VRAM + ((name & 0x07FF) << 5) + (paty * 4));
}

static inline __attribute__((always_inline))
void draw_tile_b_lut(uint8_t *scr, uint16_t name, int paty)
{
  const uint32_t pattern = md_pattern_row(name, paty);
  if (pattern == 0) {
    scr[0] = 0; scr[1] = 0; scr[2] = 0; scr[3] = 0; scr[4] = 0; scr[5] = 0; scr[6] = 0; scr[7] = 0;
    return;
  }
  const uint16_t *lut = planeb_lut[name >> 13];
  unsigned int e;
  if (name & 0x0800) {
    e = lut[pattern >> 24];          scr[0] = e >> 8; scr[1] = e;
    e = lut[(pattern >> 16) & 0xFF]; scr[2] = e >> 8; scr[3] = e;
    e = lut[(pattern >> 8) & 0xFF];  scr[4] = e >> 8; scr[5] = e;
    e = lut[pattern & 0xFF];         scr[6] = e >> 8; scr[7] = e;
  } else {
    e = lut[pattern & 0xFF];         scr[0] = e; scr[1] = e >> 8;
    e = lut[(pattern >> 8) & 0xFF];  scr[2] = e; scr[3] = e >> 8;
    e = lut[(pattern >> 16) & 0xFF]; scr[4] = e; scr[5] = e >> 8;
    e = lut[pattern >> 24];          scr[6] = e; scr[7] = e >> 8;
  }
}

#define MD_A_PAIR_HI(s, e) do { const unsigned v0_ = (e) & 0xFF, v1_ = (e) >> 8; \
    if (v0_) (s)[0] = v0_; if (v1_) (s)[1] = v1_; } while (0)
#define MD_A_PAIR_LO(s, e) do { const unsigned v0_ = (e) & 0xFF, v1_ = (e) >> 8; \
    if (v0_ && !((s)[0] & PIXATTR_HIPRI)) (s)[0] = v0_; if (v1_ && !((s)[1] & PIXATTR_HIPRI)) (s)[1] = v1_; } while (0)
#define MD_SWAP_PAIR(e) ((((e) & 0xFF) << 8) | ((e) >> 8))

static inline __attribute__((always_inline))
void draw_tile_a_lut(uint8_t *scr, uint16_t name, int paty)
{
  const uint32_t pattern = md_pattern_row(name, paty);
  if (pattern == 0) return;
  const uint16_t *lut = planeb_lut[name >> 13];
  unsigned int b, e;
  if (name & 0x0800) {
    if (name & 0x8000) {
      if ((b = pattern >> 24))          { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_HI(scr + 0, e); }
      if ((b = (pattern >> 16) & 0xFF)) { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_HI(scr + 2, e); }
      if ((b = (pattern >> 8) & 0xFF))  { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_HI(scr + 4, e); }
      if ((b = pattern & 0xFF))         { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_HI(scr + 6, e); }
    } else {
      if ((b = pattern >> 24))          { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_LO(scr + 0, e); }
      if ((b = (pattern >> 16) & 0xFF)) { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_LO(scr + 2, e); }
      if ((b = (pattern >> 8) & 0xFF))  { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_LO(scr + 4, e); }
      if ((b = pattern & 0xFF))         { e = MD_SWAP_PAIR(lut[b]); MD_A_PAIR_LO(scr + 6, e); }
    }
  } else {
    if (name & 0x8000) {
      if ((b = pattern & 0xFF))         { e = lut[b]; MD_A_PAIR_HI(scr + 0, e); }
      if ((b = (pattern >> 8) & 0xFF))  { e = lut[b]; MD_A_PAIR_HI(scr + 2, e); }
      if ((b = (pattern >> 16) & 0xFF)) { e = lut[b]; MD_A_PAIR_HI(scr + 4, e); }
      if ((b = pattern >> 24))          { e = lut[b]; MD_A_PAIR_HI(scr + 6, e); }
    } else {
      if ((b = pattern & 0xFF))         { e = lut[b]; MD_A_PAIR_LO(scr + 0, e); }
      if ((b = (pattern >> 8) & 0xFF))  { e = lut[b]; MD_A_PAIR_LO(scr + 2, e); }
      if ((b = (pattern >> 16) & 0xFF)) { e = lut[b]; MD_A_PAIR_LO(scr + 4, e); }
      if ((b = pattern >> 24))          { e = lut[b]; MD_A_PAIR_LO(scr + 6, e); }
    }
  }
}

/******************************************************************************
 *
 *  Return the Horizontal scrolling
 *
 ******************************************************************************/

static inline __attribute__((always_inline))
unsigned int get_hscroll_vram(md_rctx_t *R, int line)
{

    int mode = REG11_HSCROLL_MODE;
    unsigned int table = REG13_HSCROLL_ADDRESS ;
    int idx;

    switch (mode)
    {
    case 0: // Full screen scrolling
        idx = 0;
        break;
    case 1: // First 8 lines
        idx = (line & 7);
        break;
    case 2: // Every row
        idx = (line & ~7);
        break;
    case 3: // Every line
        idx = line;
        break;
    }

    return table + idx*4;
}
/******************************************************************************
 *
 *  Render PLANE B on screen line
 *
 ******************************************************************************/
 //__attribute__((optimize("unroll-loops")))
static inline __attribute__((always_inline))
void draw_line_b(md_rctx_t *R, int line)
{
  uint8_t *scr  = &render_buffer[PIX_OVERFLOW];

  unsigned int ntaddr = REG4_NAMETABLE_B;
  uint16_t scrollx=md_cur->hscroll_b;
  uint16_t *vsram = &VSRAM[1];
  uint8_t *end = scr + screen_width;

  //bool column_scrolling = BIT(gwenesis_vdp_regs[11], 2);
  const unsigned int column_scrolling = gwenesis_vdp_regs[11] & 0x4;
  const int lut = (gwenesis_vdp_regs[7] & 0xC0) == 0;

  // Invert horizontal scrolling (because it goes right, but we need to offset
  // of the first screen pixel)
  scrollx = -scrollx;
  uint8_t col = (scrollx >> 3) & ntw_mask;
  uint8_t patx = scrollx & 7;

  scr -= patx;
  if (!column_scrolling) {
    const uint16_t scrolly = *vsram + line;
    const uint8_t row = (scrolly >> 3) & nth_mask;
    const uint8_t paty = scrolly & 7;
    const unsigned int nt = ntaddr + row * ntwidth_x2;
    if (lut) {
      while (scr < end) {
        draw_tile_b_lut(scr, FETCH16VRAM(nt + col * 2), paty);
        col = (col + 1) & ntw_mask;
        scr += 8;
      }
    } else {
      while (scr < end) {
        draw_pattern_planeB(R, scr, FETCH16VRAM(nt + col * 2), paty);
        col = (col + 1) & ntw_mask;
        scr += 8;
      }
    }
    return;
  }
  unsigned int numcell = 0;
  while (scr < end) {
    // Calculate vertical scrolling for the current line
    uint16_t scrolly = *vsram + line;
    uint8_t row = (scrolly >> 3) & nth_mask;
    uint8_t paty = scrolly & 7;

   // unsigned int nt = ntaddr + row * (2 * ntwidth);
    unsigned int nt = ntaddr + row * ntwidth_x2;

    if (lut) draw_tile_b_lut(scr, FETCH16VRAM(nt + col * 2), paty);
    else draw_pattern_planeB(R, scr, FETCH16VRAM(nt + col * 2), paty);
    col = (col + 1) & ntw_mask;
    scr += 8;
    numcell++;

    // If per-column scrolling is active, increment VSRAM pointer
    if ((numcell & 1) == 0)
      vsram += 2;
    }
}
/******************************************************************************
 *
 *  Render PLANE A and Window on screen line
 *
 ******************************************************************************/
//_attribute__((optimize("unroll-loops")))
static inline __attribute__((always_inline))
void draw_line_aw(md_rctx_t *R, int line) {

  uint8_t *scr  = &render_buffer[PIX_OVERFLOW];

  unsigned int ntaddr = REG2_NAMETABLE_A;
  uint16_t scrollx=md_cur->hscroll_a;
  uint16_t *vsram = &VSRAM[0];

  // Check if we are in the window region only
  // if it's the case, we cancel the plane A drawing
  int Window_line = REG18_WINDOW_VPOS * 8;
  //bool window_down = BIT(gwenesis_vdp_regs[18], 7);
  int window_down = gwenesis_vdp_regs[18] & 0x80;

  int PlanA_first = PlanA_firstcol;
  int PlanA_last = PlanA_lastcol;
  int Window_last = Window_lastcol;
  int Window_first = Window_firstcol;

  if (window_down) {
    /* 2026-11-20 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the window covers the lines from VPOS*8 on
       (was "> ", which left line VPOS*8 to plane A: with VPOS 0 the top line showed plane A instead of the window) */
    if (line >= Window_line) {
      PlanA_first = PlanA_last = 0;
      Window_last = screen_width;
      Window_first = 0;
    }
  } else {

    if (line < Window_line) {
      PlanA_first = PlanA_last = 0;
      Window_last = screen_width;
      Window_first = 0;
    }
  }

  // First draw A plane
  uint8_t *pos = scr + PlanA_first; // scr + screen_width;
  uint8_t *end = scr + PlanA_last;  // scr + screen_width

   //bool column_scrolling = BIT(gwenesis_vdp_regs[11], 2);
  const unsigned int column_scrolling = gwenesis_vdp_regs[11] & 0x4;

  // Invert horizontal scrolling (because it goes right, but we need to offset
  // of the first screen pixel)
  scrollx = -scrollx;
  uint8_t col = (scrollx >> 3) & ntw_mask;
  uint8_t patx = scrollx & 7;

  unsigned int numcell = 0;
  pos -= patx;
  if (!column_scrolling) {
    const uint16_t scrolly = *vsram + line;
    const uint8_t row = (scrolly >> 3) & nth_mask;
    const uint8_t paty = scrolly & 7;
    const unsigned int nt = ntaddr + row * ntwidth_x2;
    while (pos < end) {
      draw_tile_a_lut(pos, FETCH16VRAM(nt + col * 2), paty);
      col = (col + 1) & ntw_mask;
      pos += 8;
    }
  } else
  while (pos < end) {
    // Calculate vertical scrolling for the current line
    uint16_t scrolly = *vsram + line;
    uint8_t row = (scrolly >> 3) & nth_mask;
    uint8_t paty = scrolly & 7;

   // unsigned int nt = ntaddr + row * (2 * ntwidth);
    unsigned int nt = ntaddr + row * ntwidth_x2;

    draw_tile_a_lut(pos, FETCH16VRAM(nt + col * 2), paty);

    col = (col + 1) & ntw_mask;
    pos += 8;
    numcell++;

    // If per-column scrolling is active, increment VSRAM pointer
    if ((numcell & 1) == 0)
      vsram += 2;
  }

  // Second Draw Window Plane
  int row = line >> 3;
  int paty = line & 7;
  //int wdwidth = (screen_width == 320 ? 64 : 32);
  //unsigned int nt = base_w + row * 2 * wdwidth + Window_first / 4;

  int wdwidth_x2 = (screen_width == 320 ? 128 : 64);

  unsigned int nt = base_w + row * wdwidth_x2 + Window_first / 4;

  for (int i = Window_first / 8; i < Window_last / 8; ++i) {
    draw_tile_a_lut(end, FETCH16VRAM(nt), paty);
    nt += 2;
    end += 8;
  }
}

/******************************************************************************
 *
 *  Render SPRITES on screen line
 *
 ******************************************************************************/

/* 2026-11-19 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the sprites in link order (from SAT_CACHE, as the
   loop below read them before) with the first line, the height in cells and the table index. The list is built
   again when SAT_CACHE (md_sat_gen) or the table size changes, so each line only compares the Y ranges. */
extern volatile uint32_t md_sat_gen;
volatile uint8_t md_sprite_nolimit = 0;

static void spr_list_build(md_rctx_t *R, int table_size)
{
  int sidx = 0, n = 0;
  for (int i = 0; (i < table_size) && sidx < table_size; ++i) {
    const uint8_t *cache = SAT_CACHE + sidx * 8;
    /* 2026-11-25 (GPLv3 section 5a) MegaDrive for TTGO VGA32: Y and X of a sprite are 9 bits (0-511; 10 bits only in
       the interlace mode 2, drawn by md_render_im2). They were read as 10 bits, so a sprite with the bit 9
       set was off the screen (Same! Same! Same! sets it: no sprites at all in the game) */
    spr_y0[n] = (int16_t)((((cache[0] & 0x1) << 8) | cache[1]) - 128);
    spr_sh[n] = (uint8_t)(BITS(cache[2], 0, 2) + 1);
    spr_idx[n] = (uint8_t)sidx;
    n++;
    const int link = BITS(cache[3], 0, 7);
    if (link == 0) break;
    sidx = link;
  }
  spr_n = n;
}

static inline __attribute__((always_inline))
void draw_sprites_over_planes(md_rctx_t *R, int line)
{
    uint8_t *scr;

    scr = &render_buffer[PIX_OVERFLOW];

    uint8_t *start_table = VRAM + REG5_SAT_ADDRESS;

    // This is both the size of the table as seen by the VDP
    // *and* the maximum number of sprites that are processed
    // (important in case of infinite loops in links).
    const int SPRITE_TABLE_SIZE     = (screen_width == 320) ?  80 :  64;
    const int MAX_SPRITES_PER_LINE  = (screen_width == 320) ?  20 :  16;
    const int MAX_PIXELS_PER_LINE   = (screen_width == 320) ? 320 : 256;

    bool masking = false, one_sprite_nonzero = false;
    /* 2026-11-20 (GPLv3 section 5a) MegaDrive for TTGO VGA32: md_sprite_nolimit (Shift+F8 in the sketch) draws
       the sprites past the per-line limit too; the overflow status and the masking still follow the limit */
    const int lim = !md_sprite_nolimit;
    int num_sprites = 0, num_pixels = 0;
    {
        const uint32_t g = md_sat_gen;
        if (g != spr_gen || SPRITE_TABLE_SIZE != spr_size) {
            spr_list_build(R, SPRITE_TABLE_SIZE);
            spr_gen = g;
            spr_size = SPRITE_TABLE_SIZE;
        }
    }
    for (int k = 0; k < spr_n; ++k)
    {
        const int sy = spr_y0[k];
        const int sh = spr_sh[k];
        if ((line >= sy) && (line < sy+sh*8))
        {
            const uint8_t *table = start_table + spr_idx[k]*8;
            int sx = ((table[6] & 0x1) << 8) | table[7];
            uint16_t name = (table[4] << 8) | table[5];
            const int isflipv = table[4] & 0x10;
            const int isfliph = table[4] & 0x8;
            const int sw = BITS(table[2], 2, 2) + 1;

            // Sprite masking: a sprite on column 0 masks
            // any lower-priority sprite, but with the following conditions
            //   * it only works from the second visible sprite on each line
            //   * if the previous line had a sprite pixel overflow, it
            //     works even on the first sprite
            // Notice that we need to continue parsing the table after masking
            // to see if we reach a pixel overflow (because it would affect masking
            // on next line).
            if (sx == 0)
            {
                if (one_sprite_nonzero || (sprite_overflow == line-1))
                    masking = true;
            }
            else
                one_sprite_nonzero = true;

            int row = (line - sy) >> 3;
            int paty = (line - sy) & 7;
            if (isflipv)
                row = sh - row - 1;

            sx -= 128;
            if ((sx > (-sw * 8)) && (sx < screen_width) && !masking) {

              name += row;

              if (isfliph) {
                name += sh * (sw - 1);
                for (int p = 0; (p < sw) && (!lim || num_pixels < MAX_PIXELS_PER_LINE); p++) {

                  draw_pattern_sprite_over_planes(scr + sx + p * 8, name, paty);
                  name -= sh;
                  num_pixels += 8;

                }
              } else {
                for (int p = 0; (p < sw) && (!lim || num_pixels < MAX_PIXELS_PER_LINE); p++) {

                  draw_pattern_sprite_over_planes(scr + sx + p * 8, name, paty);
                  name += sh;
                  num_pixels += 8;

                }
              }
            }
            else
                num_pixels += sw*8;

            if (num_pixels >= MAX_PIXELS_PER_LINE)
            {
                sprite_overflow = line;
                if (lim) break;
            }
            if (++num_sprites >= MAX_SPRITES_PER_LINE && lim)
                break;
        }
    }
}
static inline __attribute__((always_inline)) 
void draw_sprites(md_rctx_t *R, int line)
{
  uint8_t *scr;

  scr = &sprite_buffer[PIX_OVERFLOW];

  // uint8_t mask = mode_h40 ? 0x7E : 0x7F;
  // uint8_t *start_table = VRAM + ((gwenesis_vdp_regs[5] & mask) << 9);

  uint8_t *start_table = VRAM + REG5_SAT_ADDRESS;

  // This is both the size of the table as seen by the VDP
  // *and* the maximum number of sprites that are processed
  // (important in case of infinite loops in links).
  const int SPRITE_TABLE_SIZE = (screen_width == 320) ? 80 : 64;
  const int MAX_SPRITES_PER_LINE = (screen_width == 320) ? 20 : 16;
  const int MAX_PIXELS_PER_LINE = (screen_width == 320) ? 320 : 256;

  bool masking = false, one_sprite_nonzero = false; // overdraw = false;
  int sidx = 0, num_sprites = 0, num_pixels = 0;
  for (int i = 0; i < SPRITE_TABLE_SIZE && sidx < SPRITE_TABLE_SIZE; ++i) {
    uint8_t *table = start_table + sidx * 8;
    uint8_t *cache = start_table + sidx * 8;

    //uint8_t *cache = SAT_CACHE + sidx * 8;

    int sy = ((cache[0] & 0x1) << 8) | cache[1];
    int sx = ((table[6] & 0x1) << 8) | table[7];
    uint16_t name = (table[4] << 8) | table[5];

    int sh = BITS(cache[2], 0, 2) + 1;
    int link = BITS(cache[3], 0, 7);

    int isflipv = table[4] & 0x10;
    int isfliph = table[4] & 0x8;

    int sw = BITS(table[2], 2, 2) + 1;

    sy -= 128;
    if (line >= sy && line < sy + sh * 8) {
      // Sprite masking: a sprite on column 0 masks
      // any lower-priority sprite, but with the following conditions
      //   * it only works from the second visible sprite on each line
      //   * if the previous line had a sprite pixel overflow, it
      //     works even on the first sprite
      // Notice that we need to continue parsing the table after masking
      // to see if we reach a pixel overflow (because it would affect masking
      // on next line).
      if (sx == 0) {
        if (one_sprite_nonzero || sprite_overflow == line - 1)
          masking = true;
      } else
        one_sprite_nonzero = true;

      int row = (line - sy) >> 3;
      int paty = (line - sy) & 7;
      if (isflipv)
        row = sh - row - 1;

      sx -= 128;
      if (sx > -sw * 8 && sx < screen_width && !masking) {

        name += row;

        if (isfliph) {
          name += sh * (sw - 1);
          for (int p = 0; p < sw && num_pixels < MAX_PIXELS_PER_LINE; p++) {

            draw_pattern_sprite(scr + sx + p * 8, name, paty);
            name -= sh;
            num_pixels += 8;
          }
        } else {
          for (int p = 0; p < sw && num_pixels < MAX_PIXELS_PER_LINE; p++) {

            draw_pattern_sprite(scr + sx + p * 8, name, paty);
            name += sh;
            num_pixels += 8;
          }
        }
      } else
        num_pixels += sw * 8;

      if (num_pixels >= MAX_PIXELS_PER_LINE) {
        sprite_overflow = line;
        break;
      }
      if (++num_sprites >= MAX_SPRITES_PER_LINE)
        break;
    }

    if (link == 0)
      break;
    sidx = link;
    }

  //  if (overdraw)
  //      sprite_collision = true;
}
/******************************************************************************
 *
 *  Parse PLANE A/B size,scrolling at the start of image rendering
 *
 ******************************************************************************/
//static unsigned short current_line[320];

#undef gwenesis_vdp_regs
#undef VSRAM

/* 2026-11-25 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the values that come from registers 3 (window name
   table), 12 (H40), 16 (plane size) and 17 (window columns) are worked out again when a line's registers differ
   from the ones they were made from (they were made once a frame here, so a change in the middle of the frame was
   lost: Burning Force moves the window name table and turns the window on at a raster split at the end of an
   area, and the old table, the score panel, was shown) */

static void md_cfg_regs(md_rctx_t *R, uint8_t r3, uint8_t r12, uint8_t r16, uint8_t r17)
{
    cfg_r3 = r3; cfg_r12 = r12; cfg_r16 = r16; cfg_r17 = r17;

    int ntwidth = BITS(r16, 0, 2);
    int ntheight = BITS(r16, 4, 2);
    ntwidth = (ntwidth + 1) * 32;
    ntheight = (ntheight + 1) * 32;
    ntw_mask = ntwidth - 1;
    nth_mask = ntheight - 1;
    ntwidth_x2= ntwidth *2;

    // Window & A planes separation

    if (BIT(r12, 0))
        base_w = ((BITS(r3, 1, 5) & 0x1e) << 11);
    else
        base_w = ((BITS(r3, 1, 5) & 0x1f) << 11);


    bool window_right = BIT(r17, 7);

    // int window_is_bugged = 0;
    PlanA_firstcol = 0;
    PlanA_lastcol = screen_width;

    Window_firstcol = 0;
    Window_lastcol = 0;

    if (window_right) {

      Window_firstcol = (r17 & 0x1F) * 16;
      Window_lastcol = screen_width;

      if (Window_firstcol > Window_lastcol)
        Window_firstcol = Window_lastcol;

      PlanA_firstcol = 0;
      PlanA_lastcol = Window_firstcol;

    } else {
      Window_firstcol = 0;
      Window_lastcol = (r17 & 0x1F) * 16;
      if (Window_lastcol > screen_width)
        Window_lastcol = screen_width;

      PlanA_firstcol = Window_lastcol;
      PlanA_lastcol = screen_width;
      // if (Window_lastcol != 0)
      //      window_is_bugged = 1;
    }
}

void gwenesis_vdp_render_config()
{
#if MD_PLANEB_LUT
  if (!planeb_lut_ready)
    planeb_lut_build();
#endif
    mode_h40 = REG12_MODE_H40;
    mode_pal = REG1_PAL;
    for (int k = 0; k < 2; k++) {
      md_rctx_t *const R = &md_rctx[k];
      md_cfg_regs(R, gwenesis_vdp_regs[3], gwenesis_vdp_regs[12], gwenesis_vdp_regs[16], gwenesis_vdp_regs[17]);
    }
}

/******************************************************************************
 *
 *  Render a line on screen
 *  Get selected line and render it on screen processing each plane.
 *
 ******************************************************************************/

//#define CONV(b)   ((0b11 1110 0000 0000 0000 0000 0000 & b)>>10) | ((0b00000 1111 1100 0000 0000 & b)>>5) | ((0b0000000000011111 & b))
//#define SPACE(c)  ((0b00 0000 0000 1111 1000 0000 0000 & c)<<10) | ((0b00000 0000 0111 1110 0000 & c)<<5) | ((0b0000000000011111 & c))

#define CONV(b)   ((0x3e00000 & b)>>10) | ((0xfc00 & b)>>5) | ((0x1f & b))
#define SPACE(c)  ((0xe800 & c)<<10) | ((0x7e0 & c)<<5) | ((0x1f & c))

/* Function unused

__attribute__((optimize("unroll-loops"))) static void
blit_4to5_line(uint16_t *in, uint16_t *out) {

  uint16_t *src_row = in;
  uint16_t *dest_row = out;
  for (int x_src = 0, x_dst = 0; x_src < 256; x_src += 4, x_dst += 5) {
    uint32_t b0 = SPACE(src_row[x_src]);
    uint32_t b1 = SPACE(src_row[x_src + 1]);
    uint32_t b2 = SPACE(src_row[x_src + 2]);
    uint32_t b3 = SPACE(src_row[x_src + 3]);

    dest_row[x_dst] = CONV(b0);
    dest_row[x_dst + 1] = CONV((b0 + b0 + b0 + b1) >> 2);
    dest_row[x_dst + 2] = CONV((b1 + b2) >> 1);
    dest_row[x_dst + 3] = CONV((b2 + b2 + b2 + b3) >> 2);
    dest_row[x_dst + 4] = CONV(b3);
  }
}
*/

/* ----------------------------------------------------------------------------
 * 2026-11-12 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the line is written straight into the VGA
 * line buffer of FabGL's VGAController (320x240, one raw pixel per byte, no frame buffer and no copy).
 *   md_rows[y]   : VGA line buffers (FabGL order: pixel x is at byte x ^ 2)
 *   md_pix[i]    : raw VGA pixel of CRAM colour i (0-63), kept up to date by gwenesis_vdp_mem.c
 *   md_yofs      : first VGA line of the picture ((240 - height) / 2)
 * Shadow/highlight picks the plane or sprite colour the same way as the original embedded code.
 * -------------------------------------------------------------------------- */
uint8_t **md_rows = 0;
uint8_t md_pix[64];
uint8_t md_sync = 0;
int md_yofs = 8;

/* 2026-11-17 (GPLv3 section 5a) MegaDrive for TTGO VGA32: gwenesis_vdp_render_line is in flash (it was in IRAM).
   It runs on the other core, whose cache is not shared with the 68000 and the ROM (PSRAM), and the IRAM is
   given to the 68000 instead (2026-12-03: the run loop of m68kcore). */

static inline __attribute__((always_inline)) uint32_t md_quad(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  return (uint32_t)c | ((uint32_t)d << 8) | ((uint32_t)a << 16) | ((uint32_t)b << 24);
}

unsigned gwenesis_vdp_render_slot_bytes(void) { return sizeof(md_line_state_t); }
void gwenesis_vdp_render_set_ring(void *mem) { md_ring = (md_line_state_t *)mem; }

void gwenesis_vdp_render_capture(int line) { gwenesis_vdp_render_capture_slot(line, 0); }

void gwenesis_vdp_render_capture_slot(int line, int slot)
{
  md_line_state_t *const s = &md_ring[slot];
  s->line = line;
  memcpy(s->regs, gwenesis_vdp_regs, sizeof(s->regs));
  memcpy(s->vsram, VSRAM, sizeof(s->vsram));
  memcpy(s->pix, md_pix, sizeof(s->pix));
  unsigned int hs = gwenesis_vdp_regs[13] << 10;
  switch (gwenesis_vdp_regs[11] & 3) {
  case 1: hs += (line & 7) * 4; break;
  case 2: hs += (line & ~7) * 4; break;
  case 3: hs += line * 4; break;
  default: break;
  }
  s->hscroll_a = FETCH16VRAM(hs + 0) & 0x3FF;
  s->hscroll_b = FETCH16VRAM(hs + 2) & 0x3FF;
}

#define gwenesis_vdp_regs md_cur->regs
#define VSRAM md_cur->vsram

/* 2026-11-27 (GPLv3 section 5a) MegaDrive for TTGO VGA32: the interlace mode 2 (register 12 bits 2-1 = 11: cells of
   8 x 16 dots, 448 lines; Sonic the Hedgehog 2 uses it for the two-player screen) was not drawn at all (black screen).
   It is drawn now as one field: screen line y shows line 2y of the 448-line picture (as a field of Genesis Plus GX:
   the vertical scroll is halved, a cell covers 8 screen lines and its pattern rows are 2 * (y & 7); a sprite's Y has
   10 bits and starts at 256). Simple and slow, in flash, used only in that mode (no sprite masking, no per-line
   sprite limit status). The interlace mode 1 (bits 2-1 = 01) has the normal cells and is drawn as the normal mode
   (it was not drawn either). */
#define MD_IM2_ROW(name, r16) (*(const uint32_t *)(VRAM + (((name) & 0x03FF) << 6) + (((name) & 0x1000) ? 15 - (r16) : (r16)) * 4))

static void im2_put8(uint8_t *scr, uint32_t p, uint16_t name, int kind)
{
  const uint8_t attrs = (uint8_t)(((name & 0x6000) >> 9) + ((name & 0x8000) >> 8) + (kind == 2 ? PIXATTR_SPRITE : 0));
  if (p == 0) {
    if (kind == 0) memset(scr, 0, 8);
    return;
  }
  const uint8_t px[8] = { PIX0(p), PIX1(p), PIX2(p), PIX3(p), PIX4(p), PIX5(p), PIX6(p), PIX7(p) };
  const int fl = (name & 0x0800) ? 7 : 0;
  for (int i = 0; i < 8; i++) {
    const uint8_t v = px[i ^ fl];
    if (kind == 0) { scr[i] = v ? attrs | v : 0; continue; }
    if (!v) continue;
    if (kind == 1) {
      if ((attrs & PIXATTR_HIPRI) || !(scr[i] & PIXATTR_HIPRI)) scr[i] = attrs | v;
    } else if (attrs & PIXATTR_HIPRI) {
      if (!(scr[i] & PIXATTR_SPRITE)) scr[i] = attrs | v;
    } else if (!(scr[i] & PIXATTR_SPRITE_HIPRI)) {
      scr[i] = attrs | v;
    }
  }
}

static void im2_plane(md_rctx_t *R, int line, unsigned int ntaddr, uint16_t hscroll, const uint16_t *vsram, int kind, int from, int to)
{
  uint8_t *const scr = &render_buffer[PIX_OVERFLOW];
  const unsigned int column_scrolling = gwenesis_vdp_regs[11] & 0x4;
  const uint16_t scrollx = (uint16_t)(from - hscroll);
  unsigned int col = (scrollx >> 3) & ntw_mask;
  uint8_t *pos = scr + from - (scrollx & 7);
  uint8_t *const end = scr + to;
  unsigned int numcell = 0;
  while (pos < end) {
    const unsigned int sy = ((vsram[0] & 0x7FF) >> 1) + line;
    const unsigned int row = (sy >> 3) & nth_mask;
    const uint16_t name = FETCH16VRAM(ntaddr + row * ntwidth_x2 + col * 2);
    im2_put8(pos, MD_IM2_ROW(name, (sy & 7) << 1), name, kind);
    col = (col + 1) & ntw_mask;
    pos += 8;
    if (column_scrolling && (++numcell & 1) == 0) vsram += 2;
  }
}

static void md_render_im2(md_rctx_t *R, int line)
{
  uint8_t *const scr = &render_buffer[PIX_OVERFLOW];
  im2_plane(R, line, REG4_NAMETABLE_B, md_cur->hscroll_b, &VSRAM[1], 0, 0, screen_width);
  int a_first = PlanA_firstcol, a_last = PlanA_lastcol, w_first = Window_firstcol, w_last = Window_lastcol;
  const int wline = REG18_WINDOW_VPOS * 8;
  if ((gwenesis_vdp_regs[18] & 0x80) ? line >= wline : line < wline) {
    a_first = a_last = 0;
    w_first = 0;
    w_last = screen_width;
  }
  if (a_first < a_last) im2_plane(R, line, REG2_NAMETABLE_A, md_cur->hscroll_a, &VSRAM[0], 1, a_first, a_last);
  const int wd_x2 = (screen_width == 320 ? 128 : 64);
  unsigned int nt = base_w + (line >> 3) * wd_x2 + w_first / 4;
  for (int x = w_first; x < w_last; x += 8, nt += 2) {
    const uint16_t name = FETCH16VRAM(nt);
    im2_put8(scr + x, MD_IM2_ROW(name, (line & 7) << 1), name, 1);
  }
  const uint8_t *const start_table = VRAM + REG5_SAT_ADDRESS;
  const int table_size = (screen_width == 320) ? 80 : 64;
  const int max_sprites = (screen_width == 320) ? 20 : 16;
  int sidx = 0, num_sprites = 0, num_pixels = 0;
  for (int i = 0; i < table_size && sidx < table_size; ++i) {
    const uint8_t *const cache = SAT_CACHE + sidx * 8;
    const uint8_t *const table = start_table + sidx * 8;
    const int sy = ((((cache[0] & 0x3) << 8) | cache[1]) - 256) >> 1;
    const int sh = BITS(cache[2], 0, 2) + 1;
    const int link = BITS(cache[3], 0, 7);
    if (line >= sy && line < sy + sh * 8) {
      const int sx = (((table[6] & 0x1) << 8) | table[7]) - 128;
      const int sw = BITS(table[2], 2, 2) + 1;
      uint16_t name = (table[4] << 8) | table[5];
      int row = (line - sy) >> 3;
      const int r16 = ((line - sy) & 7) << 1;
      if (name & 0x1000) row = sh - row - 1;
      if (sx > -sw * 8 && sx < screen_width) {
        name += row;
        int step = sh;
        if (name & 0x0800) { name += sh * (sw - 1); step = -sh; }
        for (int p = 0; p < sw; p++, name += step)
          im2_put8(scr + sx + p * 8, MD_IM2_ROW(name, r16), name, 2);
      }
      num_pixels += sw * 8;
      if (num_pixels >= screen_width && !md_sprite_nolimit) break;
      if (++num_sprites >= max_sprites && !md_sprite_nolimit) break;
    }
    if (link == 0) break;
    sidx = link;
  }
}


static void md_render_line(md_rctx_t *R, int line);
void gwenesis_vdp_render_line(int line) { md_rctx_t *const R = &md_rctx[0]; md_cur = &md_ring[0]; md_render_line(R, line); }
void gwenesis_vdp_render_slot_ctx(int slot, int ctx)
{
  md_rctx_t *const R = &md_rctx[ctx];
  md_cur = &md_ring[slot];
  md_render_line(R, md_cur->line);
}
void gwenesis_vdp_render_slot(int slot) { gwenesis_vdp_render_slot_ctx(slot, 0); }

static void md_render_line(md_rctx_t *R, int line)
{
  mode_h40 = REG12_MODE_H40;
  if (gwenesis_vdp_regs[3] != cfg_r3 || gwenesis_vdp_regs[12] != cfg_r12 || gwenesis_vdp_regs[16] != cfg_r16 ||
      gwenesis_vdp_regs[17] != cfg_r17)
    md_cfg_regs(R, gwenesis_vdp_regs[3], gwenesis_vdp_regs[12], gwenesis_vdp_regs[16], gwenesis_vdp_regs[17]);

  const int im2 = BITS(gwenesis_vdp_regs[12], 1, 2) == 3;

  if (line >= (REG1_PAL ? 240 : 224))
    return;

  const int y = line + md_yofs;
  if (!md_rows || y < 0 || y >= 240)
    return;
  uint32_t *row = (uint32_t *)md_rows[y];
  const int xofs = (320 - screen_width) / 2;

  if (REG12_MODE_H40 == 0) {
    const uint8_t c = md_cur->pix[0];
    const uint32_t w = md_quad(c, c, c, c);
    for (int k = 0; k < xofs / 4; k++) { row[k] = w; row[(320 - xofs) / 4 + k] = w; }
  }

  if (REG0_DISABLE_DISPLAY)
    return;

  /* 2026-11-30 (GPLv3 section 5a) MegaDrive for TTGO VGA32: while the display is off (register 1 bit 6 = 0) the line
     shows only the background colour (register 7), as on the real VDP. The planes and sprites were drawn before, so
     screen changes (OutRun and others turn the display off while they rewrite VRAM) showed half-written pictures. */
  if (!REG1_DISP_ENABLED) {
    const uint8_t c = md_cur->pix[gwenesis_vdp_regs[7] & 0x3F];
    const uint32_t w = md_quad(c, c, c, c);
    uint32_t *const d0 = row + xofs / 4;
    for (int k = 0; k < screen_width / 4; k++) d0[k] = w;
    return;
  }

  uint8_t *pb = &render_buffer[PIX_OVERFLOW];
  uint8_t *ps = &sprite_buffer[PIX_OVERFLOW];


  if (MODE_SHI)
    memset(ps, 0, 320);

  if (im2) {
    md_render_im2(R, line);
  } else {
    draw_line_b(R, line);
    draw_line_aw(R, line);

    if (MODE_SHI)
      draw_sprites(R, line);
    else
      draw_sprites_over_planes(R, line);
  }

  uint32_t *d = row + xofs / 4;
  const int n4 = screen_width / 4;

  /* Mode Highlight/shadow is enabled */
  if (MODE_SHI) {
    for (int x = 0; x < screen_width; x++) {
      uint8_t plane = pb[x];
      uint8_t sprite = ps[x];
      if ((plane & 0xC0) < (sprite & 0xC0)) {
        switch (sprite & 0x3F) {
        case 0x3E:
        case 0x3F:
          break;
        default:
          plane = sprite;
          break;
        }
      }
      pb[x] = plane;
    }
  }
#if MD_PLANEB_LUT
  uint8_t pix[64];
  memcpy(pix, md_cur->pix, sizeof(pix));
  pix[0x00] = pix[0x10] = pix[0x20] = pix[0x30] = md_cur->pix[gwenesis_vdp_regs[7] & 0x3F];
#else
  const uint8_t *const pix = md_cur->pix;
#endif
#if MD_OUT_WORD
  const uint32_t *const pw = (const uint32_t *)pb;
  for (int k = 0; k < n4; k++) {
    const uint32_t w = pw[k];
    d[k] = md_quad(pix[w & 0x3F], pix[(w >> 8) & 0x3F], pix[(w >> 16) & 0x3F], pix[(w >> 24) & 0x3F]);
  }
#else
  for (int k = 0; k < n4; k++) {
    const uint8_t *p = pb + k * 4;
    d[k] = md_quad(pix[p[0] & 0x3F], pix[p[1] & 0x3F], pix[p[2] & 0x3F], pix[p[3] & 0x3F]);
  }
#endif
}

#undef gwenesis_vdp_regs
#undef VSRAM

void gwenesis_vdp_gfx_save_state() {
  /*
  SaveState* state;
  state = saveGwenesisStateOpenForWrite("vdp_gfx");
  saveGwenesisStateSetBuffer(state, "render_buffer", render_buffer, sizeof(render_buffer));
  saveGwenesisStateSetBuffer(state, "sprite_buffer", sprite_buffer, sizeof(sprite_buffer));
  saveGwenesisStateSet(state, "mode_h40", mode_h40);
  saveGwenesisStateSet(state, "mode_pal", mode_pal);
  saveGwenesisStateSet(state, "screen_width", screen_width);
  saveGwenesisStateSet(state, "screen_height", screen_height);
  saveGwenesisStateSet(state, "sprite_overflow", sprite_overflow);
  saveGwenesisStateSet(state, "sprite_collision", sprite_collision);
  saveGwenesisStateSet(state, "base_w", base_w);
  saveGwenesisStateSet(state, "PlanA_firstcol", PlanA_firstcol);
  saveGwenesisStateSet(state, "PlanA_lastcol", PlanA_lastcol);
  saveGwenesisStateSet(state, "Window_firstcol", Window_firstcol);
  saveGwenesisStateSet(state, "Window_lastcol", Window_lastcol);
  */
}

void gwenesis_vdp_gfx_load_state() {
  /*
    SaveState* state = saveGwenesisStateOpenForRead("vdp_gfx");
    saveGwenesisStateGetBuffer(state, "render_buffer", render_buffer, sizeof(render_buffer));
    saveGwenesisStateGetBuffer(state, "sprite_buffer", sprite_buffer, sizeof(sprite_buffer));
    mode_h40 = saveGwenesisStateGet(state, "mode_h40");
    mode_pal = saveGwenesisStateGet(state, "mode_pal");
    screen_width = saveGwenesisStateGet(state, "screen_width");
    screen_height = saveGwenesisStateGet(state, "screen_height");
    sprite_overflow = saveGwenesisStateGet(state, "sprite_overflow");
    sprite_collision = saveGwenesisStateGet(state, "sprite_collision");
    base_w = saveGwenesisStateGet(state, "base_w");
    PlanA_firstcol = saveGwenesisStateGet(state, "PlanA_firstcol");
    PlanA_lastcol = saveGwenesisStateGet(state, "PlanA_lastcol");
    Window_firstcol = saveGwenesisStateGet(state, "Window_firstcol");
    Window_lastcol = saveGwenesisStateGet(state, "Window_lastcol");
    */
}
