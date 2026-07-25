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
  minestorm.$(EXT) \
  vecsnd.$(EXT) \
  gfx.$(EXT) \
  scratch.$(EXT)

# Note: no-function-cse prevents gcc from preferring registers for bl calls
# TODO: as of GCC patches 1.30, peephole2 contains a code-breaking bug so must kill peephole2 to be safe
C_FLAGS=\
  -Os -std=c99 -DTI99 -s --save-temp -I$(LIBTI99_DIR) -fno-peephole2 -fno-builtin -fno-function-cse

all: MINES BANKCART

MINES: crt0_ea5.$(EXT) $(OBJECT_LIST)
	$(LD) crt0_ea5.$(EXT) $(OBJECT_LIST) $(LDFLAGS_EA5) -L$(LIBTI99_DIR)/buildti -lti99 -o mines.ea5.elf > ea5_mines.map
	$(ELF2EA5) mines.ea5.elf MINES
	-cp MINES* $(CLASSIC99_DSK1)

BANKCART: crt0_bankcart.$(EXT) $(OBJECT_LIST)
	$(LD) crt0_bankcart.$(EXT) $(OBJECT_LIST) $(LDFLAGS_EA5) -T linker.ld -L$(LIBTI99_DIR)/buildti -lti99 -o mines.ea5.elf > ea5_mines.map
	$(ELF2CART) mines.ea5.elf MINES_8.bin
	
# standalone reproduction of the tms9900-gcc codegen bugs found during the
# port (byte return convention mismatch, multi-byte OR testing a stale low
# byte - see repro.c for details). Compiles repro.s for inspection; the
# object is NOT linked into the game.
.PHONY: repro
repro: repro.$(EXT)

%.$(EXT): %.assembly
	$(GAS) $< -o $@

%.$(EXT): %.c
	$(CC) -c $< $(C_FLAGS) -o $@

clean:
	-rm -f *.o *.i *.s mines.ea5.elf mines.ea5.bin ea5_mines.map
