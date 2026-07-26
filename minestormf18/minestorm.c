// Mine Storm (Vectrex, GCE 1982) ported to the TI-99/4A
// Converted from the commented 6809 disassembly (minestorm.asm) to C.
//
// Rendering model per frame:
//  - player ship, active mines, seeds-in-flight and the mine-layer are
//    16x16 sprites, the sprite attribute table is rebuilt every frame
//  - landed seeds, bullets, explosions and the life markers are
//    characters, drawn via a double-buffered dirty-tile list
// Vectrex coordinates (signed 8-bit, Y up) are kept internally in the
// original 8.8 fixed point form and converted at draw time.

#include "gfx.h"
#include "vecsnd.h"

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned int u16;
typedef int s16;

#define HB(w) ((u8)((w)>>8))

//*********************
// equates
//*********************

#define BULLETS  4
#define MINES    28
#define EXPLSN   14

#define M_DUMB   0
#define M_MAG    1
#define M_FIRE   2
#define M_MFIRE  3
#define FIRBALL  4

#define P_SHPSZ  0x0C
#define P_LYRSZ  0x08
#define P_LYRBY  0x06           // mine-layer collision box (Y:X)
#define P_LYRBX  0x16

// libti99all compatibility for F18A
// Maybe to do a port of that later...
// VDP memory map:
// 0000 - 07FF - gPattern, gSpritePat (overlapped)
// 0800 - 0AFF - gImage
// 0B00 - 0B7F - gSprite
// 0B80 - 0B9F - gColor
// 0BA0        - Key    (in from host)
// 0BA1        - Joy1X
// 0BA2        - Joy1Y
// 0BA3        - Joy1Fire
// 0BA4        - Joy2X
// 0BA5        - Joy2Y
// 0BA6        - Joy2Fire
// 0BA7        - Sound data waiting (set by GPU, cleared by host)
// 0BA8 - 0BB2 - 11 Sound registers (out to host - 8x9axbcxdef - if zero skip it)
// 0BB3        - KSCAN_KEY
// 0BB4        - KSCAN_JOYX
// 0BB5        - KSCAN_JOYY
// 0BB5 - 0BFF - n/a
// 0C00 - 3FFF - GPU program space
// 4000 - 47FF - GPU RAM space

#define COLOR_WHITE 15

#define gPattern   0x000
#define gSpritePat 0x000
#define gImage     0x800
#define gSprite    0xb00
#define gColor     0xb80

#define vdpscreenchar(off, c) (*((unsigned char*)gImage + off)) = (c)
#define vdpmemcpy(dest, src, cnt) memcpy((unsigned char*)(dest), (src), (cnt))
#define vdpmemset(dest, ch, cnt) memset((unsigned char*)(dest), (ch), (cnt))

void writestring(int row, int col, const char *buf) {
    unsigned char *p = (unsigned char*)gImage + (row<<5) + col;
    while (*buf) {
        *(p++) = *(buf++);
    }
}

// this assumes we always beat the frame and just polls for scanline
// I don't think we can access the status reg, can we?
#define VDP_WAIT_VBLANK_CRU while ((*(volatile unsigned char*)0x7000) != 192) { } while ((*(volatile unsigned char*)0x7000) == 192) { }
#define VDP_CLEAR_VBLANK
#define VDP_INT_DISABLE

// inputs
#define KSCAN_KEY (*(unsigned char*)0xbb3)
#define KSCAN_JOYX (*(unsigned char*)0xbb4)
#define KSCAN_JOYY (*(unsigned char*)0xbb5)

#define JOY_LEFT	0xfc
#define JOY_RIGHT	0x04
#define JOY_UP		0x04
#define JOY_DOWN	0xfc
#define JOY_FIRE 	18

void joystfast(unsigned char unit) {
    if (unit == 2) {
        KSCAN_JOYX = (*(volatile unsigned char*)0xba4);
        KSCAN_JOYY = (*(volatile unsigned char*)0xba5);
    } else {
        KSCAN_JOYX = (*(volatile unsigned char*)0xba1);
        KSCAN_JOYY = (*(volatile unsigned char*)0xba2);
    }
}
void kscanfast(unsigned char unit) {
    if (unit == 0) {
        KSCAN_KEY = (*(volatile unsigned char*)0xba0);
    } else if (unit == 2) {
        KSCAN_KEY = (*(volatile unsigned char*)0xba6);
    } else {
        KSCAN_KEY = (*(volatile unsigned char*)0xba3);
    }
}

void *memset(void *dest, int src, int cnt) {
  char *d = (char*)dest;
  while (cnt > 0) {
    *(d++) = src;
    --cnt;
  }
  return dest;
}

void *memcpy(void *dest, const void *src, int cnt) {
    if ((dest == src) || (cnt == 0)) {
        // nothing to do anyway
        return dest;
    }
    
    char *d = (char*)dest;
    char *s = (char*)src;
    while (cnt > 0) {
        *(d++) = *(s++);
        --cnt;
    }
    return dest;
}


//*********************
// game state
//*********************

typedef struct {
    u8 flg;         // 80=moving to start, 40=idle seed, 20=zoom, 10=wait, 08=moving, 01=boom
    u8 pak;         // mine type 0-3, 4=released fireball
    u8 siz;         // current zoom value
    u8 bsz;         // base size 1-3
    u16 yw, xw;     // working position, 8.8, wraps
    s16 yd, xd;     // displacement
    u8 boxy, boxx;  // collision box
    u16 scr;        // score value (BCD)
    u8 t1, t2;      // working storage
} Mine;

typedef struct {
    u8 flg;
    s16 yd, xd;
    u16 wy, wx;
    u8 dc;
} Bullet;

typedef struct {
    u8 flg;         // 80=fatal to sweeper, 01=active
    u8 siz;         // maximum size
    u8 y, x;        // center (vectrex bytes)
    u8 cnt;         // current size
} Expl;

typedef struct {
    u8 cnt;
    void (*fn)(void);
} Timer;

static Mine minetbl[MINES];
static Bullet blttbl[BULLETS];
static Expl expltbl[EXPLSN];
static Timer tmr[4];

static u8 frame;

static u8 actply;               // 0 or 1
static u8 playrs;               // 0 = one player, 1 = two players

static u8 score1[6], score2[6], hiscore[6];
static u8 score_dirty;
static u16 mnlvl[2];            // current minefield level per player
static u8 mintbl[2][4];         // mine type tables per player (Rev C)

static u16 wshipy, wshipx;
static s16 dshipy1, dshipx1, dshipy2, dshipx2;
static u8 shiprot;
static u8 shipspd1, shipdir1, shipspd2, shipdir2;
static u8 shipcnt;
static u8 shipcnts[2];

static u8 layry, layrx;         // mine-layer position (vectrex bytes)
static u16 wlayry, wlayrx;
static s16 dlayry, dlayrx;
static u8 layrdir, layrspd;
static const u8 *layrptr;
static const u8 *mintable;      // active player's mine type table

static u8 cbullet, cmines, cexpls;
static u8 minmax;               // mine seeds available for growth
static u8 hypflag, hypcnt;
static u16 timeout;
static u8 abortf, lock;
static u8 rsmines, reseed, frctime;
static u8 sexpcnt, sexp1;

static s16 dblty, dbltx;        // displacement for new bullets

// sound trigger flags
static u8 thrsnd, explsnd, bltsnd, popsnd, firsnd, hypsnd;

// input snapshot
static s8 pot0;                 // -1 left, +1 right
static u8 s_thrst, s_fire, s_hyper, trigger;
static u8 fire_prev, hyper_prev;

// laying sequence working storage (STAR1-3)
static u8 star1, star2;
static Mine *star3;

//*********************
// data tables
//*********************
// sprite pattern chars for the 12 mine type/size combos
const unsigned char MINEPAT[12] = { 0, 4, 8, 12, 16, 20, 24, 28, 96, 100, 104, 108 };

// The Rev C level counter increments the type table digits 0,1,2,3 - but the
// intended introduction order (per the pre-Rev-C tables) is dumb, fireball,
// magnetic, magnetic fireball. Map the counter digit to the actual type here.
static const u8 TYPEMAP[4] = { M_DUMB, M_FIRE, M_MAG, M_MFIRE };

static const u8 MINSZ[4]  = { 0, 0x02, 0x07, 0x10 };    // final zoom by size
static const u8 MINSPD[4] = { 0, 0x20, 0x18, 0x10 };    // speed by size
static const u16 MINSCR[4]  = { 0x0100, 0x0500, 0x0325, 0x0750 };  // BCD by type
static const u16 MINSSCR[4] = { 0, 0x0100, 0x0035, 0x0000 };       // BCD by size
static const u8 MINBOXY[4] = { 0, 0x04, 0x08, 0x0D };
static const u8 MINBOXX[4] = { 0, 0x04, 0x08, 0x0D };

// mine-layer re-seed sequences: 2 bytes start Y:X, then (delay,dir,speed)*7
static const u8 RESEED1[] = { 0x7F,0x00, 0x28,0x20,0x30, 0x40,0x28,0x30,
    0x28,0x00,0x10, 0x30,0x10,0x40, 0x18,0x20,0x50, 0x40,0x30,0x28,
    0x30,0x08,0x60, 0x7F,0x38,0x70 };
static const u8 RESEED2[] = { 0x80,0x00, 0x40,0x00,0x30, 0x20,0x10,0x50,
    0x20,0x28,0x40, 0x30,0x3E,0x70, 0x18,0x30,0x60, 0x20,0x18,0x40,
    0x30,0x24,0x50, 0x7F,0x06,0x70 };
static const u8 RESEED3[] = { 0x00,0x7F, 0x40,0x10,0x60, 0x28,0x38,0x30,
    0x28,0x08,0x40, 0x30,0x28,0x7F, 0x20,0x18,0x30, 0x30,0x08,0x68,
    0x40,0x20,0x50, 0x7F,0x38,0x70 };
static const u8 RESEED4[] = { 0x00,0x80, 0x40,0x30,0x60, 0x38,0x18,0x30,
    0x30,0x20,0x18, 0x20,0x38,0x40, 0x28,0x10,0x60, 0x20,0x00,0x30,
    0x40,0x38,0x50, 0x7F,0x1C,0x70 };
static const u8 * const RSTABL[4] = { RESEED1, RESEED2, RESEED3, RESEED4 };

// sound effect register lists (AY reg,val pairs, 0xFF terminated)
static const u8 SS_THR[] = { 0,0x10, 1,0x00, 6,0x1F, 7,0x06, 8,0x0F, 0xFF };
static const u8 SS_BLT[] = { 2,0x39, 3,0x00, 6,0x1F, 7,0x05, 9,0x0F, 0xFF };
static const u8 SS_EXP[] = { 6,0x1F, 7,0x07, 10,0x10, 11,0x00, 12,0x38, 13,0x00, 0xFF };
static const u8 SS_POP[] = { 0,0x00, 1,0x00, 2,0x30, 3,0x00, 4,0x00, 5,0x00,
    6,0x1F, 7,0x3D, 8,0x00, 9,0x0F, 10,0x00, 11,0x00, 12,0x00, 13,0x00, 0xFF };

// mine-laying tune: note (0=G2, semitones), duration in frames, bit7 = last
#define QSC 50
#define SC8 25
static const u8 LAYTUNE[] = {
    0,SC8, 1,SC8, 0,SC8, 1,QSC, 0,SC8, 1,SC8, 0,SC8, 6,SC8, 5,SC8, 0,0x80
};

// sine table: 127*sin(2*pi*i/64)
static const s8 sintab[64] = {
      0,  12,  24,  37,  48,  60,  71,  81,  90,  98, 106, 112, 118, 122, 125, 127,
    127, 127, 125, 122, 118, 112, 106,  98,  90,  81,  71,  60,  48,  37,  24,  12,
      0, -12, -24, -37, -48, -60, -71, -81, -90, -98,-106,-112,-118,-122,-125,-127,
   -127,-127,-125,-122,-118,-112,-106, -98, -90, -81, -71, -60, -48, -37, -24, -12
};

// atan(i/16) in 64ths of a circle
static const u8 atab[17] = { 0,1,1,2,2,3,4,4,5,5,5,6,6,7,7,7,8 };

//*********************
// helpers
//*********************

static u16 rndstate = 0x2A75;
static u16 rnd(void) {
    u16 s = rndstate;
    s ^= s << 7;
    s ^= s >> 9;
    s ^= s << 8;
    rndstate = s;
    return (u8)s;
}

// form Y:X displacements from speed and direction (MLTY8).
// Direction 0 = up (+Y), increasing = counterclockwise (rotate left):
//   dy = spd*cos(dir)/16,  dx = -spd*sin(dir)/16
static void mlty8(u8 spd, u8 dir, s16 *dy, s16 *dx) {
    s8 s = (s8)spd;
    dir &= 63;
    *dy = ((s16)s * sintab[(dir+16)&63]) >> 4;
    *dx = -(((s16)s * sintab[dir]) >> 4);
}

static void mlty16(u8 spd, u8 dir, s16 *dy, s16 *dx) {
    mlty8(spd, dir, dy, dx);
    *dy <<= 1;
    *dx <<= 1;
}

// direction such that mlty8(spd,dir) moves along the vector (dy,dx)
// (the original CMPASS angle minus $10)
static u16 dir_to(u8 dy8, u8 dx8) {
    s16 y = (s8)dy8;
    s16 x = (s8)dx8;
    s16 ax = x < 0 ? -x : x;
    s16 ay = y < 0 ? -y : y;
    u8 a;
    if (ax >= ay) {
        if (ax == 0) return 48;             // zero vector, pick anything
        a = atab[(ay<<4)/ax];
    } else {
        a = 16 - atab[(ax<<4)/ay];
    }
    if (y >= 0) {
        if (x < 0) a = 32 - a;
    } else {
        if (x < 0) a = 32 + a;
        else a = (64 - a) & 63;
    }
    return (a - 16) & 63;
}

// BCD add of two 4-digit BCD values
static u16 bcdadd16(u16 a, u16 b) {
    u16 r = 0;
    u8 c = 0, i, sh = 0;
    for (i = 0; i < 4; ++i, sh += 4) {
        u8 d = ((a>>sh)&15) + ((b>>sh)&15) + c;
        c = 0;
        if (d > 9) { d -= 10; c = 1; }
        r |= (u16)d << sh;
    }
    return r;
}

// add a 4-digit BCD value to a 6-digit score (SCRADD)
static void scradd(u8 *s, u16 bcd) {
    s8 i;
    u8 c = 0;
    for (i = 5; i >= 2; --i) {
        u8 d = s[i] + (bcd & 15) + c;
        bcd >>= 4;
        c = 0;
        if (d > 9) { d -= 10; c = 1; }
        s[i] = d;
    }
    for (i = 1; i >= 0 && c; --i) {
        u8 d = s[i] + c;
        c = 0;
        if (d > 9) { d -= 10; c = 1; }
        s[i] = d;
    }
    score_dirty = 1;
}

static u8 *scoreptr(void) {
    return actply ? score2 : score1;
}

// keep the high score up to date (HISCR)
static void hiscr(const u8 *s) {
    u8 i;
    for (i = 0; i < 6; ++i) {
        if (s[i] > hiscore[i]) break;
        if (s[i] < hiscore[i]) return;
    }
    if (i == 6) return;
    for (i = 0; i < 6; ++i) hiscore[i] = s[i];
}

// symmetric collision box test (BXTEST), vectrex coordinate bytes
static u16 boxtest(u8 y1, u8 x1, u8 y2, u8 x2, u8 by, u8 bx) {
    s16 dy = (s8)(y1 - y2);
    s16 dx = (s8)(x1 - x2);
    if (dy < 0) dy = -dy;
    if (dx < 0) dx = -dx;
    return (dy <= by) && (dx <= bx);
}

// signed 16-bit overflow test for a+b=r (fireball leaving the screen)
static u16 addovf(u16 a, u16 b, u16 r) {
    return ((a ^ r) & (b ^ r) & 0x8000) != 0;
}

//*********************
// rendering
//*********************

// vectrex Y (+127 top) to screen pixel Y (0-191)
static u16 scr_y(u16 w) {
    s16 y = 96 - (((s16)((s8)HB(w)) * 3) >> 2);
    if (y < 1) y = 1;
    if (y > 191) y = 191;
    return (u16)y;
}

static u16 scr_x(u16 w) {
    return (u16)(u8)(HB(w) + 128);
}

static u16 vy_to_sy(u8 vy) {
    s16 y = 96 - (((s16)((s8)vy) * 3) >> 2);
    if (y < 1) y = 1;
    if (y > 191) y = 191;
    return (u8)y;
}

// sprite attribute list, rebuilt every frame
u8 sprtab[132];
u8 sprcnt;

static void spr(u16 yw, u16 xw, u8 patchar) {
    u8 *p;
    if (sprcnt >= 32) return;
    p = &sprtab[sprcnt<<2];
    p[0] = scr_y(yw) - 9;           // -8 center, -1 sprite convention
    p[1] = scr_x(xw) - 8;
    p[2] = patchar;
    p[3] = COLOR_WHITE;
    ++sprcnt;
}

// double-buffered dirty tile list
#define MAXDRAW 80
u16 drawoff[2][MAXDRAW];
u8 drawch[2][MAXDRAW];
u8 drawcnt[2];
u8 curbuf;

static void tile_off(u16 off, u8 ch) {
    u8 n = drawcnt[curbuf];
    if (n < MAXDRAW) {
        drawoff[curbuf][n] = off;
        drawch[curbuf][n] = ch;
        drawcnt[curbuf] = n+1;
    }
}

// screen pixel coordinates to tile; x wraps, y is expected in range.
// The top row holds the scores - never let game objects draw over it.
static void tile(u8 sy, u8 sx, u8 ch) {
    if (sy < 8) return;
    tile_off(((u16)(sy>>3)<<5) + (sx>>3), ch);
}

// tile by row and column, for positions that must not wrap
static void tile_s(s16 sy, s16 sx, u8 ch) {
    if (sy < 0 || sy > 191 || sx < 0 || sx > 255) return;
    tile((u8)sy, (u8)sx, ch);
}

// persistent tiles (landed seeds, life markers): rebuilt every frame and
// redrawn round-robin like the transient list (that repairs bullet damage),
// but NEVER queued for erase - they are erased explicitly on the frame the
// object leaves the screen (ranseed) or by the play-area wipe in swpint.
#define MAXPDRAW 40
u16 pdrawoff[MAXPDRAW];
u8 pdrawch[MAXPDRAW];
u8 pdrawcnt;

static void tile_p_off(u16 off, u8 ch) {
    if (pdrawcnt < MAXPDRAW) {
        pdrawoff[pdrawcnt] = off;
        pdrawch[pdrawcnt] = ch;
        ++pdrawcnt;
    }
}

static void tile_p(u8 sy, u8 sx, u8 ch) {
    if (sy < 8) return;
    tile_p_off(((u16)(sy>>3)<<5) + (sx>>3), ch);
}

static void hiscr(const u8 *s);

static void draw_scores(void) {
    char buf[8];
    u8 i;
    hiscr(score1);                  // keep the high score display current
    if (playrs) hiscr(score2);
    for (i = 0; i < 6; ++i) buf[i] = '0' + score1[i];
    buf[6] = 0;
    writestring(0, 1, buf);
    for (i = 0; i < 6; ++i) buf[i] = '0' + hiscore[i];
    writestring(0, 13, buf);
    if (playrs) {
        for (i = 0; i < 6; ++i) buf[i] = '0' + score2[i];
        writestring(0, 25, buf);
        // pointer marking the active player's score; redrawn only here,
        // which is enough since nothing else may draw on the top line
        vdpscreenchar(0, actply ? ' ' : '>');
        vdpscreenchar(24, actply ? '>' : ' ');
    }
    score_dirty = 0;
}

extern void snd_synchost();
static void vsync(void) {
    // now that we're fast enough, we can simulate 50hz by skipping every 6th frame
    static int framecnt = 0;
    
    snd_synchost();
    VDP_WAIT_VBLANK_CRU;
    VDP_CLEAR_VBLANK;
    
    if (++framecnt >= 6) {
        VDP_WAIT_VBLANK_CRU;
        VDP_CLEAR_VBLANK;
        framecnt = 0;
    }
    
    ++frame;
}

//*********************
// input (WAIT controller reading)
//*********************

static void input(void) {
    u8 fire = 0;
    u8 hyper = 0;
    u8 k;
    u8 unit = (playrs && actply) ? 2 : 1;   // player 2 uses joystick 2
    pot0 = 0;
    s_thrst = 0;
    s_hyper = 0;
    s_fire = 0;

    joystfast(unit);
    if (KSCAN_JOYX == JOY_RIGHT) pot0 = 1;
    else if (KSCAN_JOYX == JOY_LEFT) pot0 = -1;
    if (KSCAN_JOYY == 0x04) s_thrst = 1;
    else if (KSCAN_JOYY == 0xFC) hyper = 1;

    kscanfast(unit);
    if (KSCAN_KEY == JOY_FIRE) fire = 1;

    kscanfast(0);
    k = KSCAN_KEY;
    if (k == 'S' || k == 's') pot0 = -1;
    else if (k == 'D' || k == 'd') pot0 = 1;
    else if (k == 'E' || k == 'e') s_thrst = 1;
    else if (k == 'X' || k == 'x') hyper = 1;
    else if (k == ' ') fire = 1;

    trigger = fire;
    if (fire && !fire_prev) s_fire = 1;
    fire_prev = fire;
    if (hyper && !hyper_prev) s_hyper = 1;
    hyper_prev = hyper;
}

//*********************
// frame boundary (WAIT): flush rendering, sound, input, timers
//*********************

static void game_wait(void) {
    u8 i, prev, n;
    static u8 lastprev = 99, lastcur = 99, lastpers = 99;

    if (sprcnt < 32) {
        sprtab[sprcnt<<2] = 0xD0;
        n = (sprcnt<<2) + 1;
    } else {
        n = 128;
    }

    prev = curbuf ^ 1;

    vsync();
    
    vdpmemcpy(gSprite, sprtab, n);

    for (i = 0; i < drawcnt[prev]; ++i) {
        (*(unsigned char*)(gImage + drawoff[prev][i])) = ' ';
    }
    for (i = 0; i < drawcnt[curbuf]; ++i) {
        (*(unsigned char*)(gImage + drawoff[curbuf][i])) = drawch[curbuf][i];
    }
    for (i = 0; i < pdrawcnt; ++i) {
        (*(unsigned char*)(gImage + pdrawoff[i])) = pdrawch[i];
    }

    drawcnt[prev] = 0;
    pdrawcnt = 0;
    curbuf = prev;
    sprcnt = 0;

    if (score_dirty) draw_scores();

    snd_frame();
    input();

    for (i = 0; i < 4; ++i) {
        if (tmr[i].cnt) {
            if (--tmr[i].cnt == 0 && tmr[i].fn) tmr[i].fn();
        }
    }
}

//*********************
// sound handler (SOUND)
//*********************

static void sound_update(void) {
    u8 b;
    if (thrsnd) {
        thrsnd = 0;
        ay_list(SS_THR);
    } else if (explsnd) {
        explsnd = 0;
        ay_list(SS_EXP);
    } else if (bltsnd) {
        bltsnd = 0;
        ay_list(SS_BLT);
    } else if (popsnd || hypsnd) {
        popsnd = 0;
        hypsnd = 0;
        ay_list(SS_POP);
    }

    // slide tone A frequency up until it mutes
    b = ayreg[0] + 0x10;
    if (b >= 0xA0) ay_write(8, 0);
    else ay_write(0, b);

    // slide tone B frequency up until it mutes
    b = ayreg[2] + 0x20;
    if (b >= 0xF0) ay_write(9, 0);
    else ay_write(2, b);
}

//*********************
// explosions (SETEXP / TAIL)
//*********************

static void setexp(u8 a, u8 maxsiz, u8 vy, u8 vx) {
    Expl *e = expltbl;
    u8 i;
    for (i = 0; i < EXPLSN; ++i, ++e)
        if (!e->flg) break;
    if (i == EXPLSN) return;
    e->flg = (a & 0x80) | 1;
    if (a & 0x80) ++abortf;             // fatal to the sweeper
    e->cnt = a & 0x7F;
    e->siz = maxsiz;
    e->y = vy;
    e->x = vx;
    ++cexpls;
    ++explsnd;
}

static void draw_expl(Expl *e) {
    u8 f;
    if (e->cnt >= e->siz) f = 2;
    else f = (u8)(((u16)e->cnt * 3) / e->siz);
    if (f > 2) f = 2;
    tile(vy_to_sy(e->y), (u8)(e->x + 128), CH_EXPL(f));
}

// four ship fragments flying apart
static void draw_shipexp(void) {
    s16 sy = scr_y(wshipy);
    s16 sx = scr_x(wshipx);
    s16 o = sexp1;
    tile_s(sy-o, sx-o, CH_EXPL(1));
    tile_s(sy-o, sx+o, CH_EXPL(1));
    tile_s(sy+o, sx-o, CH_EXPL(1));
    tile_s(sy+o, sx+o, CH_EXPL(1));
}

// remaining ship markers (SHPCNT), limited to 8 per Rev C
static void shpcnt_draw(void) {
    u8 n = shipcnt;
    u8 i;
    if (!n) return;
    if (n > 8) n = 8;
    for (i = 1; i < n; ++i)
        tile_p_off((23<<5) + i, CH_LIFE);
}

// ship explosion finished: count down ships, switch players (EXPL3)
static void expl3(void) {
    --shipcnt;
    cmines = 0;
    minmax = 0;
    if (playrs) {
        shipcnts[actply] = shipcnt;
        if (shipcnts[0] == 0 && shipcnts[1] == 0) {
            lock = 1;
            return;
        }
        do {
            actply ^= 1;
        } while (shipcnts[actply] == 0);
        shipcnt = shipcnts[actply];
        score_dirty = 1;
        return;
    }
    if (shipcnt == 0) lock = 1;
}

// tail-end logic: explosions, sound, markers. Returns nonzero if the
// level loop should continue.
static u16 tail(void) {
    u8 i;
    Expl *e = expltbl;
    for (i = 0; i < EXPLSN; ++i, ++e) {
        if (!e->flg) continue;
        if (e->cnt < e->siz) {
            e->cnt += 3;
            draw_expl(e);
        }
        if (e->flg & 0x80) {
            // sweeper exploding
            if (--sexpcnt == 0) {
                expl3();
                e->flg = 0;
                --cexpls;
                continue;
            }
            if (!(frame & 1)) ++sexp1;
            draw_shipexp();
            continue;
        }
        if (e->cnt >= e->siz) {
            e->flg = 0;
            --cexpls;
        }
    }

    sound_update();
    shpcnt_draw();

    if (cexpls) return 1;
    if (abortf) return 0;
    if (cmines || minmax || layrspd) return 1;
    return 0;
}

// short tail used during the laying sequence (STAIL)
static void stail(void) {
    shpcnt_draw();
}

//*********************
// mine seeding (RANSEED / CONE)
//*********************

static u16 cone(void) {
    u8 r = rnd();
    u8 q = r & 0x30;
    u8 b = r & 0x0F;
    if (b < 4) b += 4;
    if (b > 12) b -= 4;
    return q + b;
}

// convert a random waiting seed into a growing mine of given type/size
static void ranseed(u8 type, u8 size) {
    u8 e, tries;
    Mine *m;

    if (!minmax) return;
    --minmax;

    e = rnd() & 0x1F;
    while (e > 27) e -= 4;
    for (tries = 0; tries < MINES; ++tries) {
        m = &minetbl[e];
        if (m->flg & 0xC0) break;
        if (++e > 27) e = 0;
    }
    if (tries == MINES) {           // no seed found (original would hang)
        ++minmax;
        return;
    }

    // a landed seed leaves the screen right now - this is the only frame
    // its character gets queued for erase
    if (m->flg & 0x40)
        tile(scr_y(m->yw), scr_x(m->xw), ' ');

    m->pak = type;
    m->flg = 0x20;                  // zooming up from seed
    m->bsz = size;
    m->t1 = MINSZ[size];
    m->boxy = MINBOXY[size];
    m->boxx = MINBOXX[size];
    m->scr = bcdadd16(MINSCR[type], MINSSCR[size]);
    if (size == 3) ++popsnd;        // big mines pop

    mlty8(MINSPD[size], cone(), &m->yd, &m->xd);
    ++cmines;

    if (reseed) {
        tmr[0].cnt = 0xFF;          // reset forced growth timer
        frctime = 3;
    }
}

//*********************
// mine drawing
//*********************

static void draw_mine(Mine *m) {
    u8 pat;
    if (m->pak == FIRBALL) {
        pat = SPAT_FIREBALL(frame & 1);
    } else {
        u8 b = m->bsz;
        if (b < 1) b = 1;
        pat = SPAT_MINE(m->pak & 3, b);
    }
    spr(m->yw, m->xw, pat);
}

static void draw_seed(Mine *m) {
    if (m->flg & 0x80) spr(m->yw, m->xw, SPAT_SEED);
    else tile_p(scr_y(m->yw), scr_x(m->xw), CH_SEED);
}

// nudge a landed seed sideways so two seeds never share a tile
static void seed_landed(Mine *m) {
    u8 ty = scr_y(m->yw) >> 3;
    u8 tries, j, tx;
    Mine *o;
    for (tries = 0; tries < 8; ++tries) {
        u8 moved = 0;
        tx = scr_x(m->xw) >> 3;
        for (j = 0, o = minetbl; j < MINES; ++j, ++o) {
            if (o == m || !(o->flg & 0x40)) continue;
            if ((scr_y(o->yw) >> 3) == ty && (scr_x(o->xw) >> 3) == tx) {
                m->xw += 0x0800;
                moved = 1;
                break;
            }
        }
        if (!moved) break;
    }
}

//*********************
// mine game logic (GMINE)
//*********************

static void mmove(Mine *m) {
    u16 n;
    if (m->pak == FIRBALL) {
        // released fireball dies at the screen edge
        n = m->yw + (u16)m->yd;
        if (addovf(m->yw, (u16)m->yd, n)) goto offscreen;
        m->yw = n;
        n = m->xw + (u16)m->xd;
        if (addovf(m->xw, (u16)m->xd, n)) goto offscreen;
        m->xw = n;
        draw_mine(m);
        return;
offscreen:
        m->flg = 0;
        --cmines;
        return;
    }

    if ((m->pak & 1) && !hypflag && !abortf) {
        // magnetic mine homes on the sweeper
        u8 d = dir_to((u8)(HB(wshipy) - HB(m->yw)),
                      (u8)(HB(wshipx) - HB(m->xw)));
        mlty8(MINSPD[m->bsz], d, &m->yd, &m->xd);
    }

    m->yw += m->yd;
    m->xw += m->xd;
    draw_mine(m);
}

static void mzoom(Mine *m) {
    if (m->bsz == 3 && m->siz < m->t1) {
        m->siz += 8;                // zoom large mines up
    } else {
        m->flg >>= 1;               // $20 -> $10 waiting
        m->siz = m->t1;
        m->t1 = 0x18;               // idle time
        if (!minmax && !reseed)
            tmr[2].cnt = 0x7F;      // last seed grown: schedule mine-layer
    }
    draw_mine(m);
}

static void mboom(Mine *m) {
    m->flg = 0;
    if (m->pak != FIRBALL) {
        u8 b = m->bsz - 1;
        if (b) {
            ranseed(m->pak, b);
            ranseed(m->pak, b);
        }
    }
}

static void gmine(void) {
    u8 i;
    Mine *m = minetbl;
    for (i = 0; i < MINES; ++i, ++m) {
        u8 f = m->flg;
        if (!f) continue;
        if (f & 0x80) {
            // seed moving to its initial position
            u8 x = HB(m->xw) + m->t1;
            m->xw = (u16)x << 8;
            if (x == m->t2) {
                m->flg >>= 1;       // landed, now idle
                seed_landed(m);
            }
            draw_seed(m);
        } else if (f & 0x40) {
            draw_seed(m);           // idle seed
        } else if (f & 0x20) {
            mzoom(m);
        } else if (f & 0x10) {
            if (--m->t1 == 0) m->flg >>= 1;
            draw_mine(m);
        } else if (f & 0x01) {
            mboom(m);
        } else {
            mmove(m);
        }
    }
}

//*********************
// star-sweeper (GSHIP)
//*********************

static void draw_ship(void) {
    spr(wshipy, wshipx, SPAT_SHIP((shiprot>>1) & 31));
}

// recompute bullet displacements for the current rotation (SWPROT)
static void swprot(void) {
    mlty16(0x7F, shiprot, &dblty, &dbltx);
}

static void hswprst(void) {
    shiprot = 0;
    dshipy1 = dshipx1 = 0;
    shipspd1 = shipdir1 = 0;
    dshipy2 = dshipx2 = 0;
    shipspd2 = shipdir2 = 0;
    swprot();
}

static void swprst(void) {
    wshipy = 0;
    wshipx = 0;
    hswprst();
}

static void hyper_start(void) {
    hypflag = 0x80;
    hypcnt = (rnd() & 3) + 3;
    ++hypsnd;
}

// returns nonzero while hyperspace has control of the ship
static void hyper1(void) {
    if (hypflag & 0x80) {
        if (--hypcnt) {
            // stir up a new random location each frame
            u8 x;
            wshipy = (u16)rnd() << 8;
            do {
                x = rnd();
            } while ((s8)x > 0x60 || (s8)x < (s8)0xA0);
            wshipx = (u16)x << 8;
        } else {
            hypflag >>= 1;
            hypcnt = 0x1F;
        }
        return;                     // ship not drawn
    }
    // re-appearance countdown (star field zoom in the original)
    if ((s8)hypcnt > (s8)0xE0) {
        hypcnt -= 4;
        return;
    }
    hypcnt = 0;
    hypflag = 0;
    hswprst();
}

static void gship(void) {
    if (abortf) return;

    if (hypflag || s_hyper) {
        if (!hypflag) hyper_start();
        hyper1();
        return;
    }

    if (s_thrst) {
        u8 which = 0;               // 1 = axis 1, 2 = axis 2
        if (shiprot == shipdir1) which = 1;
        else if (shiprot == shipdir2) which = 2;
        else if (shipspd1 == 0) which = 1;
        else if (shipspd2 == 0) which = 2;
        if (which == 1) {
            u8 s = shipspd1 + 0x0C;
            if (s <= 0x7F) {
                shipspd1 = s;
                shipdir1 = shiprot;
                ++thrsnd;
            }
        } else if (which == 2) {
            u8 s = shipspd2 + 0x0C;
            if (s <= 0x7F) {
                shipspd2 = s;
                shipdir2 = shiprot;
                ++thrsnd;
            }
        }
    }

    if (shipspd1) {
        shipspd1 -= 2;
        mlty8(shipspd1, shipdir1, &dshipy1, &dshipx1);
    }
    if (shipspd2) {
        shipspd2 -= 2;
        mlty8(shipspd2, shipdir2, &dshipy2, &dshipx2);
    }

    wshipy += dshipy1 + dshipy2;
    wshipx += dshipx1 + dshipx2;

    if (pot0 > 0) --shiprot;        // stick right rotates clockwise
    else if (pot0 < 0) ++shiprot;
    if (pot0) swprot();

    draw_ship();
}

//*********************
// bullets (GBULLET)
//*********************

static void gbullet(void) {
    u8 i;
    Bullet *b = blttbl;
    for (i = 0; i < BULLETS; ++i, ++b) {
        if (b->flg) {
            if (--b->dc == 0) {
                b->flg = 0;
                --cbullet;
                goto tryfire;
            }
            b->wy += b->yd;
            b->wx += b->xd;
            {
                u8 sy = scr_y(b->wy);
                u8 sx = scr_x(b->wx);
                tile(sy, sx, CH_BULLET((sy>>2)&1, (sx>>2)&1));
            }
            continue;
        }
tryfire:
        if (abortf || hypflag) continue;
        if (!s_fire) continue;
        s_fire = 0;
        ++bltsnd;
        b->flg = 1;
        b->wy = wshipy;
        b->wx = wshipx;
        b->yd = dblty;
        b->xd = dbltx;
        b->dc = 0x18;
        ++cbullet;
    }
}

//*********************
// mine-layer (MSHIP and modification timers)
//*********************

static void draw_layer_at(u8 vy, u8 vx) {
    spr((u16)vy << 8, (u16)vx << 8, SPAT_LAYER);
}

static void mship(void) {
    if (!layrspd) return;
    wlayry += dlayry;
    wlayrx += dlayrx;
    layry = HB(wlayry);
    layrx = HB(wlayrx);
    draw_layer_at(layry, layrx);
}

// fetch the next programmed motion change (INSLYR6)
static void inslyr6(void) {
    tmr[2].cnt = *layrptr++;
    layrdir = *layrptr++;
    layrspd = *layrptr++;
    mlty8(layrspd, layrdir, &dlayry, &dlayrx);
}

// random layer motion (INSLYR1)
static void inslyr1(void) {
    tmr[2].cnt = (rnd() & 0x7F) + 0x30;
    layrdir = rnd() & 0x3F;
    layrspd = rnd() + 0x10;
    mlty8(layrspd, layrdir, &dlayry, &dlayrx);
}

static void rsgrow(void);

// general mine-layer motion modification (INSLAYR, timer 3)
static void inslayr(void) {
    u8 i;
    Mine *m;

    if (!rsmines || abortf) {
        inslyr1();
        return;
    }

    // drop a new seed at the layer position
    for (i = 0, m = minetbl; i < MINES; ++i, ++m)
        if (m->flg == 0) break;
    if (i == MINES) {
        mlty8(layrspd, layrdir, &dlayry, &dlayrx);
        return;
    }

    ++minmax;
    --rsmines;
    m->yw = wlayry;
    m->xw = wlayrx;
    m->flg = 0x40;                  // idle seed
    seed_landed(m);

    if (!reseed) {
        tmr[0].fn = rsgrow;
        tmr[0].cnt = (rnd() & 0x7F) + 0x40;
        reseed = 1;
    }
    inslyr6();
}

// delayed growth of the re-seeded featured mine (RSGROW, timer 1)
static void frcgrow(void);
static void rsgrow(void) {
    ranseed(TYPEMAP[mintbl[actply][0] & 3], 3);
    tmr[0].fn = frcgrow;
}

// forced mine growth if the player stalls (FRCGROW, timer 1)
static void frcgrow(void) {
    u8 b;
    if (--frctime) {
        tmr[0].cnt = 0xFF;
        return;
    }
    b = rnd() & 3;
    if (!b) b = 1;
    ranseed(TYPEMAP[mintbl[actply][0] & 3], b);
}

// first mine-layer appearance (BEGLAYR, timer 3)
static void beglayr(void) {
    const u8 *x;
    tmr[2].fn = inslayr;
    x = RSTABL[(rnd() & 6) >> 1];
    layry = x[0];
    layrx = x[1];
    wlayry = (u16)x[0] << 8;
    wlayrx = (u16)x[1] << 8;
    layrptr = x + 2;
    inslyr6();
}

//*********************
// collisions
//*********************

static void release_fireball(Mine *m, Bullet *b) {
    u8 d, bs;
    scradd(scoreptr(), m->scr);
    ++firsnd;
    setexp(m->siz, 0x20, HB(m->yw), HB(m->xw));
    m->scr = 0x0110;
    d = dir_to((u8)(HB(wshipy) - HB(m->yw)),
               (u8)(HB(wshipx) - HB(m->xw)));
    mlty8(0x3F, d, &m->yd, &m->xd);
    b->flg = 0;
    m->boxy = 4;
    m->boxx = 4;
    bs = m->bsz - 1;
    if (bs) {
        ranseed(m->pak, bs);
        ranseed(m->pak, bs);
    }
    m->pak = FIRBALL;
    --cbullet;
}

static void cbulmin(void) {
    u8 i, j;
    Bullet *b;
    Mine *m;

    if (!cbullet) return;

    for (i = 0, b = blttbl; i < BULLETS; ++i, ++b) {
        if (!b->flg) continue;

        // bullet vs mine-layer
        if (layrspd) {
            if (boxtest(HB(b->wy), HB(b->wx), layry, layrx, P_LYRBY, P_LYRBX)) {
                b->flg = 0;
                layrspd = 0;
                tmr[2].cnt = 0;
                scradd(scoreptr(), 0x1000);
                setexp(0x30, 0x70, layry, layrx);
                --cbullet;
                return;             // original bails out entirely here
            }
        }

        // bullet vs mines
        for (j = 0, m = minetbl; j < MINES; ++j, ++m) {
            if (!(m->flg & 0x3F)) continue;
            if (!boxtest(HB(b->wy), HB(b->wx), HB(m->yw), HB(m->xw),
                         m->boxy, m->boxx)) continue;

            if (m->pak & 2) {
                release_fireball(m, b);
            } else {
                m->flg = 1;         // flag mine for explosion
                b->flg = 0;
                scradd(scoreptr(), m->scr);
                setexp(m->siz, 0x40, HB(m->yw), HB(m->xw));
                --cmines;
                --cbullet;
            }
            break;                  // next bullet
        }
    }
}

static void cminship(void) {
    u8 i;
    Mine *m;
    if (abortf || hypflag) return;
    for (i = 0, m = minetbl; i < MINES; ++i, ++m) {
        if (!(m->flg & 0x3F)) continue;
        if (!boxtest(HB(wshipy), HB(wshipx), HB(m->yw), HB(m->xw),
                     m->boxy, m->boxx)) continue;
        m->flg = 0;
        minmax = 0;
        setexp(m->siz | 0x80, 0x30, HB(wshipy), HB(wshipx));
        ++explsnd;
        --cmines;
        return;
    }
}

static void cshplyr(void) {
    if (abortf || hypflag || !layrspd) return;
    if (!boxtest(HB(wshipy), HB(wshipx), layry, layrx, P_LYRBY, P_LYRBX))
        return;
    layrspd = 0;
    tmr[2].cnt = 0;
    setexp(P_LYRSZ | 0x80, 0x30, HB(wshipy), HB(wshipx));
    ++explsnd;
}

//*********************
// level initialization (SWPINT / MINLAY / INSINT)
//*********************

static void swpint(void) {
    snd_init();
    // persistent tiles (seeds, lives) are never erased per-frame, so wipe
    // the play area (all but the score row) when the level (re)starts
    vdpmemset(gImage + 32, ' ', 768 - 32);
    pdrawcnt = 0;
    drawcnt[0] = drawcnt[1] = 0;
    tmr[0].cnt = tmr[1].cnt = tmr[2].cnt = tmr[3].cnt = 0;
    memset(minetbl, 0, sizeof(minetbl));
    memset(blttbl, 0, sizeof(blttbl));
    memset(expltbl, 0, sizeof(expltbl));
    wlayry = wlayrx = 0;
    dlayry = dlayrx = 0;
    layrspd = 0;
    abortf = 0;
    lock = 0;
    cbullet = cmines = cexpls = 0;
    sexp1 = 0;
    sexpcnt = 0x40;
    minmax = 0;
    reseed = 0;
    timeout = 0x0800;
    rsmines = 7;
    tmr[2].fn = beglayr;
    tmr[0].fn = rsgrow;
    hypflag = hypcnt = 0;
    swprst();
}

// initial mine insertion timer handler (INSINT, timer 1 during laying)
static void insint(void) {
    s8 a;
    Mine *m;

    if (--star2 == 0) return;
    ++minmax;
    tmr[0].cnt = (rnd() & 7) + 4;

    m = star3;
    m->flg = 0x80;                  // moving to initial position
    m->yw = (u16)(u8)(layry + 8) << 8;
    m->xw = (u16)layrx << 8;

    // pick a destination X, keeping a minimum distance from center
    for (;;) {
        a = (s8)rnd();
        if (a >= 0) {
            if (a < 0x10) a += 0x0C;
            if (a <= 0x60) break;
        } else {
            if (a > (s8)0xF0) a -= 0x0C;
            if (a >= (s8)0xA0) break;
        }
    }
    m->t2 = (u8)a;
    m->t1 = (a >= 0) ? 1 : 0xFF;    // step direction
    m->siz = 0;
    ++star3;
}

static void show_minefield_msg(void) {
    char buf[6];
    u16 lvl = mnlvl[actply];
    u8 i = 5;
    buf[5] = 0;
    do {
        buf[--i] = '0' + (lvl % 10);
        lvl /= 10;
    } while (lvl && i);
    writestring(5, 11, "MINE FIELD");
    writestring(7, 14, &buf[i]);
}

static void erase_minefield_msg(void) {
    writestring(5, 11, "          ");
    writestring(7, 14, "     ");
}

// lay the mine field and grow the first four large mines (MINLAY)
static void minlay(const u8 *table) {
    mintable = table;
    layry = 0x7F;
    layrx = 0x00;
    star1 = 0x7F;                   // layer zoom value
    tmr[0].fn = insint;
    tmr[0].cnt = 0x20;
    star3 = minetbl;
    star2 = MINES + 1;
    tune_start(LAYTUNE);

    // the mine-layer sweeps down the screen dropping seeds
    for (;;) {
        stail();
        if (!(frame & 1)) --star1;
        game_wait();
        tune_frame();
        gmine();
        if (star1 == 0) break;
        draw_layer_at(layry, layrx);
        --layry;
    }

    // the tune does not play past the laying sequence (as the original);
    // leaving it running lets its volume writes hold the noise channel open
    tune_stop();

    // grow four large mines while the player can already fly and shoot
    tmr[0].cnt = 0;
    star1 = 4;
    star2 = 0x7F;
    {
        u8 msg = 1;
        while (star1) {
            if (star2) {
                --star2;
            } else if (!(frame & 0x1F)) {
                --star1;
                ranseed(TYPEMAP[mintable[star1] & 3], 3);
            }
            game_wait();
            if (msg) {
                if (s_fire) {           // first shot clears the message
                    erase_minefield_msg();
                    msg = 0;
                } else {
                    // redraw every frame so it stays on top of the
                    // seed characters drawn by the dirty-tile flush
                    show_minefield_msg();
                }
            }
            gmine();
            gship();
            gbullet();
            cbulmin();
            tail();
        }
        if (msg) erase_minefield_msg();
    }
}

//*********************
// level transition (FALL) and game over
//*********************

#define FALLSTARS 16

// star field: dots zooming out from the center, wrapping back when they
// pass the rim (replaces the FSTAR/ZSTAR vector fields with sprites).
// As on the original, the field only covers about half the screen width
// and height around the (centered) player.
static void draw_fallstars(u8 *zstar) {
    u8 i;
    for (i = 0; i < FALLSTARS; ++i) {
        u8 a = (i<<2) + 2;          // spread directions off the axes
        u8 r = (zstar[i] += 3) & 0x3F;
        s8 vy = (s8)(((s16)sintab[(a+16)&63] * r) >> 7);
        s8 vx = (s8)(((s16)sintab[a&63] * r) >> 7);
        spr((u16)(u8)vy << 8, (u16)(u8)vx << 8, SPAT_SEED);
    }
}

static void fall(void) {
    u8 t = 0xA0;
    u8 i;
    u8 zstar[FALLSTARS];
    for (i = 0; i < FALLSTARS; ++i)     // staggered radii, as I_STARS
        zstar[i] = 0x16 + i * 0x0F;
    snd_init();
    for (;;) {
        s8 v = (s8)HB(wshipy);
        if (v) wshipy = (u16)(u8)(v > 0 ? v-1 : v+1) << 8;
        v = (s8)HB(wshipx);
        if (v) wshipx = (u16)(u8)(v > 0 ? v-1 : v+1) << 8;
        {
            u8 r = shiprot & 0x3F;
            if (r) {
                if (r > 0x1F) ++r; else --r;
                shiprot = r & 0x3F;
            }
        }
        swprot();
        draw_ship();
        draw_fallstars(zstar);
        game_wait();
        if (HB(wshipy) == 0 && HB(wshipx) == 0 && (shiprot & 0x3F) == 0) {
            if (--t == 0) break;
        }
    }
}

// increment the mine type table, a base-4 counter (REVC_0)
static void bump_types(u8 *t) {
    u8 i, c;
    if (t[0] + t[1] + t[2] + t[3] == 12) return;    // maxed out
    c = 1;
    for (i = 0; i < 4 && c; ++i) {
        c = (t[i] == 3);
        t[i] = (t[i] + 1) & 3;
    }
}

static void gameover(void) {
    snd_init();                     // don't let a lingering effect drone on
    // clear the field: persistent seed/life tiles are not erased per-frame
    vdpmemset(gImage + 32, ' ', 768 - 32);
    pdrawcnt = 0;
    drawcnt[0] = drawcnt[1] = 0;
    hiscr(score1);
    if (playrs) hiscr(score2);
    score_dirty = 1;
    while (timeout) {
        --timeout;
        game_wait();
        // redrawn every frame: the dirty-tile erase pass for leftover
        // seed/explosion characters would otherwise punch holes in it
        writestring(11, 11, "GAME OVER");
        if (s_fire) break;
    }
    writestring(11, 11, "         ");
}

//*********************
// title / option select (SELOPT replacement)
//*********************

static void title_select(void) {
    u8 done = 0;
    snd_init();
    vdpmemset(gImage, ' ', 768);
    // 32-column screen: col = (32 - strlen) / 2
    writestring(6, 8,  "MINE STORM F18A!");             // 16 chars
    writestring(10, 6, "PRESS 1 OR 2 PLAYERS");         // 20 chars
    writestring(12, 8, "OR FIRE TO START");             // 16 chars
    writestring(16, 2, "JOYSTICK 1 OR S D E X SPACE");  // 27 chars
    playrs = 0;
    score_dirty = 1;
    while (!done) {
        game_wait();
        rnd();                      // stir the random generator
        kscanfast(0);
        if (KSCAN_KEY == '1') done = 1;
        else if (KSCAN_KEY == '2') { playrs = 1; done = 1; }
        else if (s_fire) done = 1;
    }
    vdpmemset(gImage, ' ', 768);
    score_dirty = 1;
}

static void newgame_init(void) {
    memset(score1, 0, 6);
    memset(score2, 0, 6);
    memset(mintbl, 0, sizeof(mintbl));
    mnlvl[0] = mnlvl[1] = 1;
    actply = 0;
    shipcnt = 5;
    shipcnts[0] = shipcnts[1] = 5;
    score_dirty = 1;
}

//*********************
// main
//*********************

// VDP registers to load
// 0000 - 07FF - gPattern, gSpritePat (overlapped)
// 0800 - 0AFF - gImage
// 0B00 - 0B7F - gSprite
// 0B80 - 0B9F - gColor
unsigned char regs[8] = {
    0x00, 0xe2, 0x02, 0x2e, 0x00, 0x16, 0x00, 0x01
};

int main(void) {
    VDP_INT_DISABLE;
    VDP_CLEAR_VBLANK;
    
    // since we load to VDP, we can have the character set, color, and screen
    // all preloaded. We do need to set up the VDP registers though.
    // regs are bytes at 0x6000
    memcpy((void*)0x6000, regs, 8);    
    // and since we're the F18A, let's also turn off the sprite limits
    *(unsigned char*)0x601e = 32;
    // and just to look slightly different, we'll recolor black and white
    // host will take care of resetting it. Palette at 0x5000. 0RGB format.
    // colors roughly sampled from a real screenshot, slightly cyan
    // black
    *(unsigned int*)0x5002 = 0x123;
    // white
    *(unsigned int*)0x501e = 0x3ff;

#if 0
    set_graphics(VDP_SPR_16x16);
    VDP_SET_REGISTER(VDP_REG_COL, COLOR_BLACK);

    charset();
    
    // pattern table and sprite pattern table share VDP >0800 in this mode;
    // see gfx.h for the character partition
    vdpmemcpy(gSpritePat + 1024, SPRITE_PATTERNS, 1024);            // ship rotations
    vdpmemcpy(gSpritePat, SPRITE_PATTERNS + 1024, 256);             // mines 0-7
    vdpmemcpy(gSpritePat + 768, SPRITE_PATTERNS + 1280, 256);       // mines 8-11, fireball, seed, layer
    vdpmemcpy(gPattern + CHAR_BASE*8, CHAR_PATTERNS, NUM_CHAR_PATTERNS*8);
    vdpmemset(gColor, 0xF0, 32);            // white on transparent
    vdpmemset(gImage, ' ', 768);
#endif

    snd_init();

    for (;;) {
        title_select();
        newgame_init();

        for (;;) {
            // LVLN1: (re)start the current level
            swpint();
            minlay(mintbl[actply]);

            // LVLN3: main game loop
            do {
                game_wait();
                gmine();
                gship();
                gbullet();
                mship();
                cbulmin();
                cminship();
                cshplyr();
            } while (tail());

            if (abortf) {
                if (lock) {
                    gameover();
                    break;          // back to the title page
                }
                continue;           // ship lost: restart the level
            }

            // LEVELN: level completed
            fall();
            bump_types(mintbl[actply]);
            {
                u8 d = mnlvl[actply] % 10;
                if (d == 0 || d == 4 || d == 8) ++shipcnt;
            }
            ++mnlvl[actply];
        }
    }

    return 0;
}
