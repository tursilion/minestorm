// AY-3-8910 to SN76489 sound wrapper for Mine Storm on the TI-99/4A
#include "vecsnd.h"

unsigned char ayreg[16];

// array of 11 bytes for sound out to sound chip
#define SNDOUTBYTE(off, val) *((unsigned char*)(0xba8+off)) = val;

// GPU sets to 1 when sound frame complete, host sets to 0 when done
// SOUND WILL BLOCK UNTIL THIS IS ZERO
#define SOUNDSREADY *((volatile unsigned char*)0xba7)

// sound.h
#define NOISE_VOL	0xF0

// envelope approximation: one generator, restarted on writes to reg 13,
// decays one volume step every other frame
static unsigned char env_vol;

// last noise control byte written, to avoid resetting the LFSR needlessly
static unsigned char last_noise;

// current volume of a channel, honoring the envelope-mode bit
static unsigned char chanvol(unsigned char c) {
    unsigned char v = ayreg[8+c];
    if (v & 0x10) return env_vol;
    return v & 0x0f;
}

// update the SN tone channel volume for AY channel c (0-2), honoring the mixer
static void update_tone_vol(unsigned char c) {
    unsigned char att = 15;
    if (0 == (ayreg[7] & (1<<c))) {         // tone enabled in mixer
        unsigned char v = chanvol(c);
        if (v) att = 15-v;
    }
    SNDOUTBYTE(2+(c*3), (0x90 | (c<<5) | att));
}

// update SN noise volume: loudest channel with noise enabled in the mixer
static void update_noise_vol(void) {
    unsigned char nv = 0;
    unsigned char c;
    for (c = 0; c < 3; ++c) {
        if (0 == (ayreg[7] & (8<<c))) {
            unsigned char v = chanvol(c);
            if (v > nv) nv = v;
        }
    }
    SNDOUTBYTE(10, NOISE_VOL | (15-nv))
}

// map AY noise period to the closest SN fixed shift rate (white noise)
static void update_noise_mode(void) {
    unsigned char p = ayreg[6] & 0x1f;
    unsigned char mode;
    if (p <= 19) mode = 0xE4;           // N/512
    else if (p <= 40) mode = 0xE5;      // N/1024
    else mode = 0xE6;                   // N/2048
    if (mode != last_noise) {
        last_noise = mode;
        SNDOUTBYTE(9, mode);
    }
}

// update the SN tone period for AY channel c.
// AY: f = 1.5MHz/(16*P)   SN: f = 3.58MHz/(32*N)  ->  N = P * 1.19
static void update_tone_freq(unsigned char c) {
    unsigned int p = ((ayreg[c*2+1] & 0x0f) << 8) | ayreg[c*2];
    p = p + (p>>3) + (p>>4);
    if (p > 1023) p = 1023;
    if (p == 0) p = 1;
    SNDOUTBYTE(c*3, 0x80 | (c<<5) | (p & 0x0f));
    SNDOUTBYTE(c*3+1, (p>>4) & 0x3f);
}

void ay_write(unsigned char reg, unsigned char val) {
    reg &= 0x0f;
    ayreg[reg] = val;
    
    switch (reg) {
        case 0: case 1: update_tone_freq(0); break;
        case 2: case 3: update_tone_freq(1); break;
        case 4: case 5: update_tone_freq(2); break;
        case 6: update_noise_mode(); break;
        case 7:
            update_tone_vol(0);
            update_tone_vol(1);
            update_tone_vol(2);
            update_noise_vol();
            break;
        case 8: case 9: case 10:
            update_tone_vol(reg-8);
            update_noise_vol();
            break;
        case 13:
            env_vol = 15;               // any shape: restart, then decay
            update_tone_vol(0);
            update_tone_vol(1);
            update_tone_vol(2);
            update_noise_vol();
            break;
        default: break;                 // 11,12 stored only
    }
}

void ay_list(const unsigned char *list) {
    while (*list != 0xFF) {
        unsigned char r = *list++;
        unsigned char v = *list++;
        ay_write(r, v);
    }
}

// we are fast enough to just block and wait for the host
void snd_synchost() {
    SOUNDSREADY = 1;
    while (SOUNDSREADY) { }

    // zero them out so the host only needs to process new data
    for (int i=0; i<11; ++i) {
        SNDOUTBYTE(i, 0);
    }
}

void snd_init(void) {
    unsigned char i;
    for (i = 0; i < 16; ++i) ayreg[i] = 0;
    ayreg[7] = 0xFF;
    env_vol = 0;
    last_noise = 0;
    
    // mute the SN
    SNDOUTBYTE(2, 0x9f);
    SNDOUTBYTE(5, 0xbf);
    SNDOUTBYTE(8, 0xdf);
    SNDOUTBYTE(10, 0xff);

    // make sure the host gets it
    snd_synchost();
}

void snd_frame(void) {
    // envelope decay approximation. NOTE: do not gate this on
    // (ayreg[8]|ayreg[9]|ayreg[10]) - the compiler miscompiles multi-byte
    // OR conditions (stale low byte tested); decaying unconditionally when
    // env_vol is set is cheap and always correct.
    if (env_vol != 0) {
        --env_vol;
        if (ayreg[8] & 0x10) update_tone_vol(0);
        if (ayreg[9] & 0x10) update_tone_vol(1);
        if (ayreg[10] & 0x10) update_tone_vol(2);
        update_noise_vol();
    }
}

//*********************
// tune player
//*********************

// AY periods for notes G3.. in semitones (1.5MHz clock)
// (one octave above the original G2 tune, which sits too low for the SN)
static const unsigned int noteperiod[8] = {
    478, 452, 426, 402, 380, 359, 339, 320
};

static const unsigned char *tune_pos;
static unsigned char tune_dur;      // frames left in current note
static unsigned char tune_last;     // nonzero if current note is the last
static unsigned char tune_age;      // frames since note started, for fade
static unsigned int tune_per;       // current note period

static void tune_note(void) {
    unsigned char note = tune_pos[0];
    unsigned char dur = tune_pos[1];
    tune_per = noteperiod[note & 7];
    tune_pos += 2;
    tune_last = dur & 0x80;
    tune_dur = dur & 0x7f;
    if (tune_dur == 0) tune_dur = 128;
    tune_age = 0;
    ay_write(7, 0x3E);              // tone A only
    ay_write(8, 15);
}

void tune_start(const unsigned char *notes) {
    tune_pos = notes;
    tune_note();
}

void tune_stop(void) {
    tune_pos = 0;
    ay_write(8, 0);
}

unsigned char tune_frame(void) {
    unsigned char v;
    if (tune_pos == 0) return 0;

    // refresh the note frequency every frame - the effect slides in the
    // game's sound handler write to the same registers
    ay_write(0, tune_per & 0xff);
    ay_write(1, tune_per >> 8);

    // fade the note (rough approximation of the FADE66 envelope)
    ++tune_age;
    v = 15 - (tune_age>>2);
    if (v < 7) v = 7;
    ay_write(8, v);

    if (--tune_dur == 0) {
        if (tune_last) {            // that was the last note
            tune_pos = 0;
            ay_write(8, 0);
            return 0;
        }
        tune_note();
    }
    
    return 1;
}
