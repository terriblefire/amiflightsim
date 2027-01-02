# Amiga Fight Simulator

An open world civil flight simulator for accelerated Amigas (68030 at 50MHz and up, AGA),
to be built from real-world scenery and navigation data. GPL v2 or later, see `COPYING`.

**To fly it**, download `amifs.lha` from the
[vLATEST release](https://github.com/terriblefire/amiflightsim/releases/tag/vLATEST), unpack it
anywhere on your Amiga (`lha x amifs.lha`) and double-click the icon for your processor. Nothing is
installed. It comes with Scotland; `amifs-england-wales.lha` and `amifs-ireland.lha` (so far Northern Ireland) add their
parts when they are unpacked in the same place. All of it takes 115 MB of disk. It is a test release: it has been run on a real 68060, but never on a real 68030.

So far: the flat-shaded renderer, real scenery of the whole United Kingdom with 329 airports, starting at EGPK (Glasgow
Prestwick), and a light aircraft of the Cessna 172 class to fly over it, with the six basic
instruments. The airports have their buildings, runway markings and lights, and working PAPIs. The radio is spoken as well as shown,
everybody in a voice of their own. You hear the engine, the air, the wheels and the stall warner.

## Building it

    make -j8             build/amifs.030 and build/amifs.060, and the Mac tools
    make fetch           download the scenery's source data to cache/ (make does it if need be)
    make -j8 test        unit tests
    make -j2 test-amiga  Amiga frames in FS-UAE against the Mac's, byte for byte, and flights at random
    make test-voice-060  the radio's voice in FS-UAE against the Mac's, sample for sample
    make test-input      keys, played into the emulated Amiga
    make bench           relative timings of the 68030 build
    make run CPU=68030   fly it in FS-UAE
    make release         build/release/amifs.lha, the drawer for an Amiga

On the Amiga, the drawer `scenery` goes beside the program, with `uk.nav`, `uk.plans` and a drawer for each part of the country, whose
`.world` files are 104 km square. Any of the parts will do: what is not there is open sea. Without any there is only a small made-up test scene, and without the last no planning of flights.

It needs `m68k-amigaos-gcc`, `vasmm68k_mot`, Python 3.11, and `~/git/aimatic` for the emulator.

## Flying it

| Control | |
|---|---|
| Cursor keys, joystick | the stick: down pulls the nose up |
| Shift and cursor keys | look left, right or (down) behind, for as long as they are held; with two of them half way between: left and up is 45 degrees to the left |
| A / Z | more / less power |
| , / . | left / right pedal: rudder, and nose wheel on the ground |
| F / R | flaps down / up a notch |
| T / G | trim nose down / up: tap for a little, hold for more |
| B | brakes |
| S | the sound of the flight off, and on again; not the radio |
| M | the GPS and radios, on and off |
| P | the GPS with its approaches |
| L | the GPS with the flight plan |
| N | the GPS with the airspace near and ahead, when it says MSG |
| O | on an approach: go round |
| Space | what to say on the talking radio; then the number of it |
| W | set the wind, and again for what it means on the runways |
| [ / ] | turn the course of a VOR |
| C | course straight to the VOR |
| I | needles show the GPS or the navigation radio |
| F6 | swap the standby frequency into use |
| Return | back to the holding point |
| Esc | the main menu, while the flight waits; it closes the GPS or the radio first |

The menu has new flights, saving and loading them, and quitting; Esc again goes on with the flight. Saved flights are
files in the drawer `flights` beside the program. They have all of it: where you are, the weather, the radios, the
clearance, the others and the plan. They fit only the version and the scenery that saved them.

For a new flight choose where from and where to, by typing a part of the name or the code. All of the UK can be
planned, but only flown from where there is scenery. Then the rules, the height and the route, with left and right.
IFR routes are those NATS publishes between the two airports, for the level that you will fly; where there are none
it says so, and goes straight. Some need RNAV1, which this aircraft does not have, and it says that too. VFR goes out and in
by the lanes of the airports, or by reference points if they have no lanes, the shortest first, and the last one is
straight there. In yellow is the airspace on the way that needs a clearance.

The planned way is in the GPS when you begin, and it leads from point to point. L shows it: Return flies along the leg to
the chosen point, D straight there.

An IFR flight needs its clearance before it takes off. Press Space and choose OPEN IFR FLIGHT PLAN, with the ground
controller or the tower. They clear you to the destination, with the way out, the level and a code for the
transponder. READ BACK, and then you may ask for departure. If the route begins with a published departure that this
aircraft can fly, the GPS has it from then on. CANCEL IFR makes it a VFR flight. Nobody checks yet that you keep to
the route and the level.

You start at the holding point of the runway in use, behind its yellow lines and flashing lights,
without a clearance: ask the tower for one before you cross them.

Air traffic control talks to you by text, on the frequency you have tuned: the tower, approach, and
the recorded information. Other aircraft use the nearest airfield with a tower: two light ones fly
circuits, and a jet comes and goes if there is an ILS and enough runway. The tower puts all of you in
one order to land, tells you whom to follow and when to turn in. The aircraft and their call signs are made up.

Out of an airport in a control zone you need a clearance to fly by eye, and the time for it is before you are ready. When you
check in, Ground or the tower asks for your route out or whether you want circuits; REQUEST VFR CLEARANCE asks for it later, or
for another one. READY FOR DEPARTURE is on the menu once you have read it back. Space shows the visual reference points of the airport,
those towards the GPS's destination first; MORE shows the next ones. They clear you to leave the zone by the one you choose, not
above a height: 2000 feet, or more over hills, unless `lanes.json` knows better. If the GPS leads nowhere yet it
leads to that point. For circuits they clear you for those, not above 1500 feet over the ground. Near a reference point REPORT says
that you are there and which way you fly: G-IG, CUMNOCK, SOUTHBOUND. At the one where you leave they send you to the next
frequency.

It is the same on the way in. Check in with approach, or the tower if there is none, while you are still outside; if the GPS
leads there they ask where you want to enter, and otherwise REQUEST JOIN AND LANDING does it. The shortest way is
the first on the list. They clear you to enter by that point, again not above a height. Report there, and you go to the
tower to join the circuit.

Say READY FOR DEPARTURE once: the tower keeps your place and calls you, by the rules of the CAA's manuals for controllers
(CAP 493) and for radio (CAP 413). LINE UP AND WAIT is onto the runway, but not off it yet. BEHIND THE LANDING BOEING, LINE
UP BEHIND means when that one has passed you. Take off only when cleared to, and at once if it is IMMEDIATE: somebody is about
to land. Behind a departing aircraft of over 17 tonnes you wait two minutes for its wake, or three if you start more
than 200 metres along the runway; behind a light one, only until it is off the ground. If you are too slow
onto the runway for one that lands, they take the clearance back and call you again.

The sound of the flight is calculated, not recorded: the engine's revolutions follow the throttle and the speed, as with a fixed
propeller, and it is softer while somebody speaks. It takes one sound channel on each side, and the radio's voice the others.

To change frequency when told to: read it back, F6, then Space and CHECK IN, which says who and where
you are and what you are doing. The first words at the foot of the view say what to press. With the
tower on the ILS that call is enough to be cleared to land, or told whom you follow.
To change your plan in the air choose CONTACT WITH REQUEST, wait for PASS YOUR MESSAGE, then press
Space again for what can be asked: with the tower, to leave the circuit, make the next landing a full
stop or a touch and go, get vectors for the ILS, or orbit where you are; with approach, to land by eye,
divert to where the GPS leads, or orbit. On the ground it cancels a departure. If another aircraft is
within a mile and 500 feet they may tell you to wait, and call you back.

Approach hands you to the next airport when you leave and come nearer to it, or when you ask with
REQUEST HANDOVER: to where the GPS leads, or else the nearest ahead that can hear you.

All of the UK's airports that we have data for are built. Where no holding points are mapped you start on the runway.

On the way, information services look after you: away from an airport, its controllers send you to the one for the
area, such as Scottish Information, which passes you on at the area's edge and to your destination when you come near. The
GPS has their frequency too, behind those of the nearest airport on the RADIO page. Everybody gives you a squawk code of
their own, set when you read it back; it is shown in the GPS, under the ground speed. 7000 is for when you have none.

The GPS works like the well-known panel units with a talking and a navigation radio. It covers the
view while it is up, and the aircraft keeps flying. Its other keys are written beside the screen:

| Key | On the GPS |
|---|---|
| F1 F2 / F3 F4 | tune the standby frequency: MHz / kHz |
| F5 | tune the other radio |
| F7 F8 | page: course, map, nearest places, frequencies of the nearest airport, procedures, airspace |
| - = | map range, or the line in a list |
| Return | the line's frequency to standby |
| Return, on the map | a pointer: see below |
| DEL or Backspace | back; on the map, less of it |
| D | choose a place, and again to go straight there; with the map's pointer on a reference point, straight to that; on a loaded approach, straight to its point |

The map has airspace in green, traffic zones dotted, and airways in grey. DEL takes things off it in three
steps, shown after the range: first airways, lanes and the zones for transponders and radios, then controlled
airspace and reference points, then all but the land and you. Nothing that only starts at FL195 or above is shown.

Yellow diamonds are visual reference points: places to find by eye, where the tower sends light aircraft
on their way in and out. They are on the map up to 10 miles. A dashed yellow line, up to 5 miles, is the middle of
an entry and exit lane; you fly with it on your left. Put the pointer on a diamond for its name, bearing and
distance, and press D to go straight there. The lanes are not a clearance, and air traffic control does not know of
either yet.

To see what an airspace is, press Return for a pointer, move it with F7 F8 and - =, and press Return again:
its page has its class, limits, and who controls it. There - = goes through those that lie over one another,
Return puts the frequency on standby, and DEL goes back.

MSG lights up when you come near an airspace at your height, or will be in it within ten minutes. N shows
which: the page lists up to nine, the most urgent first. N again goes back to what you had before.

The course page has DIS, DTK (the track you want), BRG, GS, TRK (the track you make good, with the
wind's drift in it) and ETE. Turn until TRK is the same as DTK and you stay on the line.

To fly a departure, an arrival or an approach press P and choose the airport and kind, then which, and
for an approach where to join it, with Return each time. An ILS goes to standby: F6 puts it into use,
or it goes into use by itself on the way to the final fix. The GPS then leads from point to point and says what height to be at.
On the way in the needles go over to the ILS by themselves. If you do not see the runway, O leads round
to the hold. Return on a point of the loaded procedure flies the leg to it.

A height with + is the lowest allowed there, with - the highest; FL070 is 7000 feet. KT is the most
speed. A GPS approach has no beam: on its last leg SLOPE says how high you should be at the moment.
Coming in, load an approach that begins where the arrival ended.

The departures, arrivals and GPS approaches are the ones published by NATS, without the climb straight
ahead that begins a departure. The ILS approaches are generated from the beacons, waypoints and
elevation data: the published ones are only on charts.

The wind is set at the surface and at four heights above it: - and = choose the line, F1 F2 turn it
and F3 F4 set the speed. Heights not set by hand follow the surface, stronger and from further right.
Between them it blends, unless SHEAR gives a height over the ground where the surface wind ends at
once. BURST is a microburst of that much outflow: a mile before the runway, or somewhere near.
SHEAR lights on the panel when the wind takes more from the aircraft than full power gives.

What the needles show is also at the top of the view. On the heading dial an arrow is the course and
a bar shows where it is: fly towards the bar. Green is the radio, magenta the GPS. The yellow bar is
the ILS glide slope: above the middle, you are too low. All headings are true, not magnetic.

To take off: hold A for full power, pull gently at 55 knots, and climb at about 75. To land:
65 knots with flaps down, power off over the threshold, and pull back slowly to touch down.

## Timings and scenery

`amifs BENCH` shows the test views five times and writes the timings to `amifs.log`.

The scenery is made by `tools/make_world.py` from Copernicus elevation, ESA WorldCover land cover,
NATS's UK beacons, frequencies, waypoints, visual reference points and procedures, FlightGear's airport layouts, and
OpenStreetMap's buildings (few have a height there, so most heights are guesses). NATS does not allow its
data sets to be passed on as they are, so `tools/fetch.sh` downloads them. What is made from them is only in
`uk.nav`, and [its terms](https://nats-uk.ead-it.com/cms-nats/opencms/en/agb/) allow that, at your own
risk. The pack's credits file has to go with it.

## The radio's voice

`AmiFS-voice` goes beside the program, which starts it. Without it the radio is text only. It is
[Flite](https://github.com/festvox/flite) of Carnegie Mellon University (its own, BSD-like licence) with its 8 kHz American
voice. `tools/flite.py` takes the part that is needed and makes our changes; the voice data is unpacked when it is built, and
the arithmetic is in whole numbers, so one program serves the 68030 and the 68060 and needs no FPU. On a 68060 at 50 MHz the
making of the sound takes about 6% as long as the sound. It gets at most 22% of the processor from AmiFS.
All of a call is made before it is played, so it does not break up, and its text appears when it starts. If a sound is not
ready after 30 seconds, the text comes without it.

Pitch, speed and size of a voice are drawn at random for each person and each session. `data/<country>/spoken.txt` has the names
that have to be spelled differently to be said right. `build/voice-host LINES OUT.wav WAV` lets you hear a text on the Mac, and
`AmiFS-voice "some words"` on the Amiga.

## Gazetteers

There is one for each country, in `data/<country>/gazetteer.json`; so far the UK's. It has the aerodromes
with their runways, frequencies and ILSs, the beacons, and the published ILS approaches: heights, tracks,
minima and what to do when going round. All have the same form, which is explained at the top of the file.

`make gazetteer COUNTRY=uk` makes it again, for a new edition of the AIP: put its date in
`tools/fetch.sh` first. The approaches are only published as charts, which `tools/uk_charts.py` downloads
and reads. What it reads has to agree with the rest of the chart and with NATS's data set; a chart that
does not, or that cannot be read, is listed in the output and in the file. The charts stay in `cache/`: they may
not be passed on. For another country, write a `tools/<country>.py` like `tools/uk.py`.

AmiFS does not use the gazetteer yet.

The same command makes `data/<country>/airspace.json`: control zones and areas, aerodrome traffic zones, danger,
prohibited and restricted areas, and the airways with their points. `make_world.py` puts it
into the scenery for the GPS's map, unless it only starts at FL195 or above. Areas for
drones, gas, kites and gliders, and those used only to plan flights, are not in the file.

It also makes `data/<country>/information.json`: the flight information areas, by day, with who answers in each, and the
squawk codes that each airport gives out. The UK's are read from two charts of the AIP and from NATS's list of codes.

It also makes `data/<country>/routes.json`, from NATS's Standard Route Document: the routes between two airports of the
country that it publishes, with their levels. `tools/make_plans.py` packs those of all countries for the planning,
with all their airports, into `uk.plans`.

It also makes `data/<country>/visual.json`, the visual reference points of the whole country (the UK has 404),
from a list that NATS brings out when something in it changes; its date is in `tools/fetch.sh` too.
`data/<country>/lanes.json` has the entry and exit lanes and is kept by hand, so far for Prestwick and Glasgow. To add an
aerodrome, read paragraph 7 or so of AD 2.22 in its part of the AIP, trace the lines from OpenStreetMap, and run
`.venv/bin/python tools/visual.py`: it checks that each begins at the zone's edge and at its reference point, and ends at
the traffic zone or another lane. A lane has two heights. The AIP's ceiling is a limit for poor visibility, not what
is cleared; `cleared` is, with who says so, and is null where nobody has. `make_world.py` packs both files like the airspace.
The lines are from OpenStreetMap, (c) its contributors, under the ODbL.

## Flying it from a script

`tools/drive.py` (run it with `.venv/bin/python`) starts AmiFS in an emulator, hidden or with
`--window`, at the holding point or in the air. It presses keys, takes pictures of the Amiga's screen and
reads height, speed and needles. Without arguments it says how.
