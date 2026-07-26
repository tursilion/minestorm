// AY-3-8910 (Vectrex PSG) to SN76489 (TI-99/4A) sound wrapper for Mine Storm
//
// The game writes AY register/value pairs exactly as the original did; this
// layer keeps a register mirror and converts to SN76489 commands.
// Limitations (by design, for now):
//  - envelope hardware is approximated by a simple per-frame volume decay
//  - noise period is mapped to the closest SN fixed shift rate
//  - the mixer is evaluated only for channel mutes and noise volume routing

#ifndef VECSND_H
#define VECSND_H

// AY register mirror (equivalent of REG0.. at $C800)
extern unsigned char ayreg[16];

// write one AY register (the original WRREG)
void ay_write(unsigned char reg, unsigned char val);

// send a list of reg,val pairs terminated with 0xFF (the original PSGLST)
void ay_list(const unsigned char *list);

// silence everything and clear the mirror (the original INTPSG)
void snd_init(void);

// per-frame sound processing (envelope decay approximation)
void snd_frame(void);

// simple tune player for the mine-laying tune (SPLAY/REPLAY/REQOUT).
// notes: pairs of (note number, duration in frames); duration bit 7 marks
// the final note. Note 0 = G2, semitone steps.
void tune_start(const unsigned char *notes);
// returns nonzero while the tune is still playing
unsigned char tune_frame(void);
// stop the tune immediately and silence its channel
void tune_stop(void);

#endif
