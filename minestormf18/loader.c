// Loader for Minestorm - this one runs from RAM so I don't need to worry about paging...

#include "vdp.h"
#include "f18a.h"
#include "kscan.h"
#include "sound.h"
#include "system.h"
#include "string.h"

#define BIN2INC_HEADER_ONLY
#include "VDP_0000_BOOT_0C00.c"
#undef BIN2INC_HEADER_ONLY
#include "VDP_0000_BOOT_0C00.c"

// 12 bytes of interface
unsigned char bufin[12];
unsigned char bufout[8];

int main() {
    // unlock the F18A
    if (!detect_f18a()) {
        // fail if no F18A 
#ifdef COLECO        
        // - overkill to draw in this much code, but we can afford it on the Coleco side
        set_graphics(0);
        charset();
        vdpmemset(gColor, 0xf0, 32);
        vdpmemcpy(64, "F18A NOT FOUND", 14);
        for (;;) { }
#else
        lib99_exit(0);
#endif        
    }

    // copy the program and data over to the VDP
    vdpmemcpy(0, VDP_0000_BOOT_0C00, SIZE_OF_VDP_0000_BOOT_0C00);
    
    // tell the GPU to start
    startgpu_f18a(0xc00);
    
    // now we just need to service it. The API lives from 0xBA0 to 0xBB2 and it works like this:
    // 1) Read from 0xBA7 to 0xBB2 - this is the sound control data, detailed below
    // 2) read keyboard and joysticks
    // 3) write keyboard and joysticks and 0 to 0xba0 though 0xba7 - the latter tells the GPU
    //    that we have handled the last frame and it can proceed.
    // We do this as fast as possible to minimize latency. The GPU's only pause will be if
    // we don't acknowledge the sound data.
    
    for (;;) {
        // build the return data
        kscanfast(0);
        bufout[0] = KSCAN_KEY;
        joystfast(1);
        bufout[1] = KSCAN_JOYX;
        bufout[2] = KSCAN_JOYY;
        kscanfast(1);
        bufout[3] = KSCAN_KEY;
        joystfast(2);
        bufout[4] = KSCAN_JOYX;
        bufout[5] = KSCAN_JOYY;
        kscanfast(2);
        bufout[6] = KSCAN_KEY;
        bufout[7] = 0;  // sound ack, but we only write it if it was set below

        // fetch the sound control bytes - each position is the next register
        // if the command part of the byte is 0, there's no update
        vdpmemread(0xba7, bufin, 12);
        if (bufin[0]) {
            // there is data to process
            for (int i=1; i<8; i+=3) {
                if (bufin[i]) {
                    // tone command
                    SOUND(bufin[i]);
                    SOUND(bufin[i+1]);
                }
                if (bufin[i+2]) {
                    // volume
                    SOUND(bufin[i+2]);
                }
            }
            // last two bytes are noise
            if (bufin[10]) {
                SOUND(bufin[10]);
            }
            if (bufin[11]) {
                SOUND(bufin[11]);
            }
            
            // write entire packet including the sound ack
            vdpmemcpy(0xba0, bufout, 8);
        } else {
            // skip the sound ack so we don't race it setting
            vdpmemcpy(0xba0, bufout, 7);
        }
        
        if (check_reset()) break;
    }
    
    reset_f18a();
    lib99_exit(0);
    
    return 0;
}
