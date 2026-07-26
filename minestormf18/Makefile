# Mine Storm for the TI-99/4A (EA5 format, runs from 32k RAM)

# Paths to TMS9900 compilation tools
# ( Set in environment to override paths )
TMS9900_DIR?=~/newtms9900-gcc/newgcc9900/bin
ELF2EA5_DIR?=~/gcc9900/bin

# libti99ALL location
LIBTI99_DIR?=/mnt/d/work/libti99ALL

# for copying to Classic99
CLASSIC99_DSK1?=/mnt/d/classic99/DSK1/

EXT=o

# Full paths to the executables used
GAS=$(TMS9900_DIR)/tms9900-as
LD=$(TMS9900_DIR)/tms9900-ld
CC=$(TMS9900_DIR)/tms9900-gcc
AR=$(TMS9900_DIR)/tms9900-ar
ELF2EA5=$(ELF2EA5_DIR)/elf2ea5
ELF2CART=/mnt/d/work/ti/Elf2BankedCart/elf2bankedcart

LDFLAGS_EA5=\
  --section-start .text=a000 --section-start .data=2080 -M

OBJECT_LIST=\
  loader.$(EXT) 

# Note: no-function-cse prevents gcc from preferring registers for bl calls
# TODO: as of GCC patches 1.30, peephole2 contains a code-breaking bug so must kill peephole2 to be safe
C_FLAGS=\
  -Os -std=c99 -DTI99 -s --save-temp -I$(LIBTI99_DIR) -fno-peephole2 -fno-builtin -fno-function-cse

all: MINES CARTVER

MINES: crt0_ea5.$(EXT) $(OBJECT_LIST) VDP_0000_BOOT_0C00.c
	$(LD) crt0_ea5.$(EXT) $(OBJECT_LIST) $(LDFLAGS_EA5) -L$(LIBTI99_DIR)/buildti -lti99 -o loader.ea5.elf > ea5_loader.map
	$(ELF2EA5) loader.ea5.elf LOADER
	-cp LOADER* $(CLASSIC99_DSK1)

CARTVER: crt0_scratch.$(EXT) loader_cart.$(EXT)
	$(LD) crt0_scratch.$(EXT) loader_cart.$(EXT) --section-start .text=603a --section-start .data=8320 -M -L$(LIBTI99_DIR)/buildti -lti99 -o loader_cart.ea5.elf > ea5_loadercart.map
	$(ELF2EA5) -initdata -iknowhatimdoing loader_cart.ea5.elf LOADERCART

%.$(EXT): %.assembly
	$(GAS) $< -o $@

%.$(EXT): %.c
	$(CC) -c $< $(C_FLAGS) -o $@

clean:
	-rm -f *.o *.i *.s mines.ea5.elf mines.ea5.bin ea5_mines.map
