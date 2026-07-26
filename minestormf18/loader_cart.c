// Loader for Minestorm - this one runs from ROM

#include "vdp.h"
#include "f18a.h"
#include "kscan.h"
#include "sound.h"
#include "system.h"

// 12 bytes of interface
unsigned char bufin[12];
unsigned char bufout[8];

int main() {
    // unlock the F18A
    if (!detect_f18a()) {
        // reboot if no F18A
        __asm__ volatile ("blwp @>0000");
    }

    // we are assuming that we are a 16k cartridge sitting in the second half
    // of a 32k cartridge... so our two pages are >6004 and >6006.
    // We further assume that this program lives on both pages so we can switch with impunity.
    // copy the program and data over to the VDP
    // the original code needed about 1430 bytes... but we only need both pages to hold as much as this
    // copy code here needs. We'll work that out as we go. Note that changes mean you might need
    // to work it all out again!! Note we do the VDP copies inline so we don't have to worry about
    // libti99 being paged out.
    
    // --- VDP copy code ---
    
    // switch over to >6006 and copy the second page first, so we can truncate this loader
    // earlier on that page to make some extra room. Note we are starting a little later so
    // that we can save some memory by not storing the SIT. We can't use libti99 here, so
    // just do it inline.
    // Remember these addresses were worked out as I went along...
    *(volatile unsigned int*)0x6006 = 0;
    VDP_SET_ADDRESS_WRITE(0x0c00);
    for (unsigned int i=0x60CE; i<0x8000; ++i) {
        // 0x1fc2 bytes for 0xc00
        VDPWD(*(unsigned char*)i);
    }

    // make sure we're on >6004 and copy the first block, which starts after 
    // this program and fills the rest of the page. We have libti99 again.
    *(volatile unsigned int*)0x6004 = 0;    // this is the last instruction in bank 3
    
    // copy the character set
    vdpmemcpy(0x0000, (unsigned char*)0x664a, 0x800);
    
    // copy the rest of the program
    vdpmemcpy(0x2b32, (unsigned char*)0x6e4a, 0xFC2);
    
    // turn off sprites
    vdpchar(0xb00, 0xd0);
    
    // set the color table
    vdpmemset(0xb80, 0xf0, 32);
    
    // GPU will clear the screen
    
    // --- VDP Copy complete ---
    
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
