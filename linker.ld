/* 
 32k banked cartridge with 32k RAM support
 Fixed banks are copied into 32k by the CRT0.
 The cartridge builder deal with how that works,
 and we will assume a maximum size of 24k (the
 entire high memory bank). All other pages here
 become 8k. 
 This particular game doesn't need all 24k, but that's okay.
*/

OUTPUT_FORMAT("elf32-tms9900", "elf32-tms9900",
              "elf32-tms9900")
OUTPUT_ARCH(tms9900)
ENTRY(_start)
SEARCH_DIR("/home/tursi/gcc9900/tms9900/lib");

/* banked offset of 58 bytes to account for header space */
/* We also make the 24k block smaller by 58*3 so we can store it across 3 banks */
/* Although this script gives 24k, note we lose an extra */
/* 116 bytes for the headers in page 2 and 3 (58 bytes each) */

MEMORY
{
    INIT(xr) : ORIGIN = 0x6000, LENGTH = 512

    FIXED(xrw) : ORIGIN = 0xA000, LENGTH = 24402
    STACK(xrw) : ORIGIN = 0x2000, LENGTH = 8K
    SCRATCH(rw) : ORIGIN = 0x8340, LENGTH = 48
    
    FLASH(XR) : ORIGIN = 0, LENGTH = 32K
}

/* scratchpad usage (inferred and investigated)
   TI Interrupt configured to minimum usage

8300-831F   C workspace
8320-833F   C interrupt workspace (sound will use all of it)
8340-836F   free (though floating point will use from 834A on)
8370        VDP RAM top (we don't care)
8374        KSCAN mode
8375        Key
8376        Joystick Y
8377        Joystick X
8378        Rnd seed
8379        VDP Interrupt timer
837B        VDP status byte mirror
837C        GPL Status (may be important)
837E-83BF   free
83C0-83DF   Interrupt workspace, includes flags, VDPR1 mirror, screen timeout and interrupt hook
83E0-83FF   GPLWS (unplanned peripheral interrupts could use any of it)
*/

SECTIONS {
    PROVIDE (__executable_start = 0xA000); 

    PROVIDE (stext = .);
    
    . = 0x6000;
    
    loader :
    {
        crt0_bankcart.o
    } > INIT AT> FLASH
    
    . = 0xA000;
    fixed :
    {
        minestorm.o(.text .rodata)
        vecsnd.o(.text .rodata)
        gfx.o(.text .rodata)
        scratch.o(.text .rodata)
        *libti99.a:*(.text .rodata)
    } > FIXED AT> FLASH
    
    PROVIDE (etext = .);

    /* bank0, 1 and 2 are used for the 24k of fixed code */

    . = 0x2080;
    PROVIDE(sdata = .);
    .data : 
    { 
        *(.data) 
    } > STACK AT> FLASH
    PROVIDE(edata = .);
    
    PROVIDE(sbss = .);
    .bss :  
    { 
        *(.bss) 
        libti99.a:*(.bss)  
    } > STACK AT> FLASH

    PROVIDE(ebss = .);
   
    _end = .; 
    PROVIDE (end = .);
}
