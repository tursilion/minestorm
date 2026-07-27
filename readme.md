20260726b

Quick Claude port of Minestorm from the Vectrex to the TI, using libti99all.

32k is required, joystick or keyboard (but keyboard is not recommended.)



An F18A port for the TI is also provided, as well as a ColecoVision version.

This version does NOT require any memory expansion, just the F18A.



The loader program is very simple and could be easily ported to any other

platform that supports the F18A - it just needs to copy the data to VDP,

start the GPU, and the manage interface between the keyboard and sound chip.



If you have a system with an AY sound chip, you could even remove the SN

emulation from inside the GPU code, though that's an extra step ;) You can

contact me if you're interested and want help.



