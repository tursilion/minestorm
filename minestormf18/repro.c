// Standalone reproduction of two tms9900-gcc codegen bugs found during the
// Mine Storm port (2026-07-24). Compile with the same flags as the game:
//
//   tms9900-gcc -c repro.c -Os -std=c99 -DTI99 -s --save-temp \
//       -fno-peephole2 -fno-builtin -fno-function-cse -o repro.o
//
// (or "make repro" in this directory), then inspect repro.s.
// Both bugs were worked around in the game (unsigned int returns, || instead
// of |), so this file exists only to reproduce them for a compiler fix.
//
// ---------------------------------------------------------------------------
// BUG 1: byte-return convention mismatch across a call
// ---------------------------------------------------------------------------
// A non-inlined function returning unsigned char places the return value in
// the HIGH byte of r1 (the callee ends with swpb r1 / andi r1,>3F00 or
// similar). When the CALLER uses the return value directly in word
// arithmetic (here: an array index), it was observed to mask the LOW word:
//
//     bl   @ret_byte
//     mov  r1, r3
//     andi r3, >3F        ; <- tests the LOW byte; the value is in the HIGH
//                         ;    byte, so the index is always 0
//
// Observed in minestorm.c: gmine()'s inlined homing code consuming the
// return of dir_to(); magnetic mines always got direction 0.
// When the return value is instead stored to an unsigned char variable, the
// caller uses movb (high byte) and the code works - the two consumers
// disagree about where the byte lives.
//
// ---------------------------------------------------------------------------
// BUG 2: multi-operand byte OR merges a stale low byte
// ---------------------------------------------------------------------------
// OR-ing three unsigned char globals and testing a bit compiled to:
//
//     movb @g1, r1
//     movb r1, r2
//     socb @g2, r2        ; high bytes merged correctly so far
//     movb @g3, r3        ; movb writes the HIGH byte; low byte of r3 is
//     soc  r3, r2         ; STALE - word OR merges that garbage into r2
//     andi r2, >10        ; <- tests bit 4 of the garbage LOW byte only
//                         ;    (the real data would need andi >1000)
//     jeq  ...
//
// So the branch depends on whatever the caller left in r3's low byte.
// Observed in vecsnd.c: snd_frame()'s envelope-decay gate
// ((ayreg[8]|ayreg[9]|ayreg[10]) & 0x10) randomly never ran, leaving the
// noise channel stuck on after an explosion sound completed.
// ---------------------------------------------------------------------------

typedef unsigned char u8;

// pass/fail results, observable in a debugger or from a test harness
volatile u8 fail1;
volatile u8 fail2;

u8 g1, g2, g3;

const u8 table[64] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
   16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
   32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
   48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
};

// The math is irrelevant; the function just has to return an unsigned char
// and not be inlined (dir_to in the game escaped inlining by size; here we
// force it). The return expression mirrors dir_to's "(a - 16) & 63", which
// compiled to: srl r3,8 / ai r3,>FFF0 / mov r3,r1 / swpb r1 / andi r1,>3F00
// - i.e. the result parked in the HIGH byte of r1.
static u8 __attribute__((noinline)) ret_byte(u8 x) {
    u8 a = x;
    u8 i;
    for (i = 0; i < 4; ++i) {
        a = (u8)(a + table[a & 0x3F]);
        a ^= (u8)(x >> i);
    }
    return (a - 16) & 63;
}

// BUG 1 consumer: return value used directly in word arithmetic / indexing.
// With g1 = 5, both calls return the same nonzero value in 0..63; the
// miscompiled caller indexes table[0] instead, so v != check.
static void __attribute__((noinline)) bug1(void) {
    u8 check = ret_byte(g1);        // stored to a byte: this path works
    u8 v = table[(ret_byte(g1) + 0) & 0x3F];  // word index: this breaks
    fail1 = (v != check);           // expected 0; miscompiled build gives 1
                                    // (whenever ret_byte(g1) != 0)
}

// BUG 2 consumer: this mirrors snd_frame() from the game verbatim - the
// simple form "if ((g1|g2|g3) & 0x10) fail2 = 0;" compiles CORRECTLY
// (socb chain plus srl before the mask); the bug needs this exact shape:
// array operands, the same bytes re-tested inside, and calls in the body.
// That combination made the third operand arrive via movb into a register
// with a stale low byte, merged with a word soc.
u8 arr[16];
u8 env;
u8 used;

static void __attribute__((noinline)) use(u8 c) {
    used |= (u8)(1 << c);
}

static void __attribute__((noinline)) bug2(void) {
    if ((arr[8] | arr[9] | arr[10]) & 0x10) {
        if (env) {
            --env;
            if (arr[8] & 0x10) use(0);
            if (arr[9] & 0x10) use(1);
            if (arr[10] & 0x10) use(2);
            use(3);
        }
    }
}

int main(void) {
    g1 = 5;
    bug1();

    // arr[10] carries the tested bit; env allows the inner body to run.
    // A correct build must reach use(2) and use(3), setting used = 0x0C.
    // The miscompiled build takes the outer branch only if a stale register
    // byte happens to have bit 4 set, so used is often left 0.
    arr[8] = 0;
    arr[9] = 0;
    arr[10] = 0x10;
    env = 1;
    used = 0;
    bug2();
    fail2 = (used != 0x0C);

    // returns 0 when the compiler is fixed
    return fail1 + fail2;
}
