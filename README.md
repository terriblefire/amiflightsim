# AmiFS

An open world civil flight simulator for accelerated Amigas (68030 at 50MHz and up, AGA),
to be built from real-world scenery and navigation data. GPL v2 or later, see `COPYING`.

So far: the flat-shaded renderer, 104 km square of real scenery round EGPK (Glasgow
Prestwick), and a light aircraft of the Cessna 172 class to fly over it, with the six basic
instruments. The airport has its buildings, runway markings and lights, and working PAPIs. There is no wind, engine sound or radio navigation yet.

    make -j8             build/amifs.030 and build/amifs.060, and the Mac tools
    make fetch           download the scenery's source data to cache/ (make does it if need be)
    make -j8 test        unit tests
    make -j2 test-amiga  Amiga frames in FS-UAE against the Mac's, byte for byte
    make test-input      keys, played into the emulated Amiga
    make bench           relative timings of the 68030 build
    make run CPU=68030   fly it in FS-UAE

On the Amiga, `egpk.world` goes in the same drawer as the program; without it there is only a
small made-up test scene.

It needs `m68k-amigaos-gcc`, `vasmm68k_mot`, Python 3.11, and `~/git/aimatic` for the emulator.

| Control | |
|---|---|
| Cursor keys, joystick | the stick: down pulls the nose up |
| A / Z | more / less power |
| , / . | left / right pedal: rudder, and nose wheel on the ground |
| F / R | flaps down / up a notch |
| T / G | trim nose down / up |
| B | brakes |
| Return | back to the runway |
| Esc | quit |

To take off: hold A for full power, pull gently at 55 knots, and climb at about 75. To land:
65 knots with flaps down, power off over the threshold, and pull back slowly to touch down.

`amifs BENCH` shows the test views five times and writes the timings to `amifs.log`.

`src/amiga/c2p8.s` is NovaCoder's chunky to planar routine from AmiQuake.

The scenery is made by `tools/make_world.py` from Copernicus elevation, ESA WorldCover land cover,
FlightGear's airport layouts, OurAirports, and OpenStreetMap's buildings (few have a height there,
so most heights are guesses). The pack's credits file has their terms, and has to go with it.
