#!/bin/sh
# Start the Walkabout test machine in WinUAE (native Linux port).
#
#   tools/walktest.sh            start it (window)
#   tools/walktest.sh --config   only write the config and print its path
#
# The machine: A1200 (AGA) with a 68040 + FPU, 2 MB chip, 128 MB fast RAM,
# Kickstart 3.2.2, the System folder from make_testsys.py as DH0:, this
# repository as Walkabout: (WA:), WinUAE's bsdsocket emulation for
# networking, the serial port on TCP 127.0.0.1:$WA_SERIAL_PORT for a Shell,
# the parallel port (printer) writing to $BASE/printer.out, and a UAEGfx
# graphics card if Picasso96 is installed on the test disk.

set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
BASE=${WA_TEST_DIR:-$HOME/Amiga/BoingTest}
ROM=${WA_KICKSTART:-$HOME/Downloads/Amiga/AmigaOS 3.2.2/Update3.2.2/ROMs/A1200.47.111.rom}
PORT=${WA_SERIAL_PORT:-2323}
CONF=$BASE/walktest.uae

[ -d "$BASE/System" ] || { echo "No $BASE/System; run tools/make_testsys.py first." >&2; exit 1; }
[ -f "$ROM" ] || { echo "Kickstart ROM not found: $ROM (set WA_KICKSTART)" >&2; exit 1; }

cat > "$CONF" <<EOF
config_description=Walkabout test machine (A1200, 68040, AmigaOS 3.2.2)
use_gui=no
kickstart_rom_file=$ROM
chipset=aga
chipset_compatible=A1200
chipmem_size=4
fastmem_size=0
z3mem_size=128
cpu_model=68040
fpu_model=68040
cpu_compatible=false
cpu_cycle_exact=false
cpu_24bit_addressing=false
cpu_speed=max
cachesize=16384
nr_floppies=1
floppy0type=0
filesystem2=rw,DH0:System:$BASE/System,1
filesystem2=rw,WA:Walkabout:$HERE,-128
bsdsocket_emu=true
unix.serial_port=TCP://127.0.0.1:$PORT
unix.parallel_port=$BASE/printer.out
serial_direct=true
sound_output=none
gfx_width_windowed=1280
gfx_height_windowed=1024
gfx_linemode=double
gfx_flickerfixer=true
gfx_center_horizontal=smart
gfx_center_vertical=smart
EOF

# An RTG card (UAEGfx, 32 MB) when Picasso96 is on the test disk;
# WA_RTG=0 leaves it out.
if [ "${WA_RTG:-1}" != 0 ] && [ -f "$BASE/System/Libs/Picasso96/rtg.library" ]; then
    printf 'gfxcard_size=32\ngfxcard_type=ZorroIII\n' >> "$CONF"
fi

if [ "$1" = "--config" ]; then
    echo "$CONF"
    exit 0
fi
# WinUAE dies of SIGPIPE when a serial TCP client disconnects mid-write;
# an ignored signal stays ignored across exec, so ignore it here.
trap '' PIPE
# SDL/Qt on XWayland so xdotool can send input to the window.
SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-x11} QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-xcb} exec winuae -f "$CONF"
