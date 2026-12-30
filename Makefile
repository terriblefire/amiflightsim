# AmiFS: a flight simulator for accelerated Amigas.
#
#   make             build the Mac tools and both Amiga versions
#                    (the Mac tools and "make test" also work on Linux)
#   make world       the EGPK scenery pack, build/world/egpk.world, and the routes, egpk.plans, from the data in cache/
#   make gazetteer   data/uk/gazetteer.json, airspace.json, routes.json and visual.json from the UK's AIP and its charts (COUNTRY=uk)
#   make fetch       download that data (180 MB; only what is missing)
#   make test        unit tests on the Mac (-j runs the parts of any test side by side)
#   make test-amiga  render the test views on both Amiga versions in FS-UAE, and
#                    compare them with the Mac's, byte for byte
#   make test-input  play keys into the Amiga, and check where it flies
#   make bench   relative timings on an emulated 68030, for comparing versions of the
#                transform and fill code. They are not what a real Amiga does.
#   make shot        a picture of the Amiga's actual display (build/shot/)
#   make run         fly it in FS-UAE (CPU=68060 or 68030)
#   make release     build/release/amifs.lha: a drawer to unpack and run on an Amiga
#   make test-icon   start the programs of that drawer the way Workbench does
#   make clean
#
# build/amifs.030 is for the 68030, build/amifs.060 for the 68060. (The 68060 traps
# some 68030 instructions, so each has its own.) Neither uses an FPU.

MAKEFLAGS += -r
SHELL := /bin/bash
.SECONDARY:
.DELETE_ON_ERROR:

PYTHON  := python3.11 -I
CC68    := m68k-amigaos-gcc
VASM    := vasmm68k_mot
NDK_INC ?= /opt/amiga/m68k-amigaos/ndk-include
AIMATIC ?= $(HOME)/git/aimatic
export AIMATIC
CPU     ?= 68060

WARN    := -Wall -Wextra -Werror
CORE    := $(wildcard src/core/*.c src/render/*.c)
HOST    := src/host/main.c src/host/png.c
HOST_LOOPS := build/host/host/fill.o build/host/host/points.o build/host/host/sort.o
AMIGA_C := $(wildcard src/amiga/*.c)
AMIGA_S := $(wildcard src/amiga/*.s)
SINTAB  := build/gen/sintab.c

SANITIZE    := -fsanitize=undefined,bounds
ifeq ($(shell uname),Darwin)
# Not the address sanitizer: it hangs as it starts on macOS 27. The tests run under
# Apple's guard allocator instead, which faults on any access past a heap block.
GUARD       := DYLD_INSERT_LIBRARIES=/usr/lib/libgmalloc.dylib
# The system zlib by path: -lz can find a stray copy in /usr/local/lib first.
LIBZ         = $(shell xcrun --show-sdk-path)/usr/lib/libz.tbd
else
SANITIZE    += -fsanitize=address
LIBZ        := -lz
endif
HOST_CFLAGS := -std=gnu99 -O2 -g $(WARN) $(SANITIZE) -fno-sanitize-recover=undefined -Isrc -MMD -MP
# -fbbb: all of this compiler's own optimizations (its default) but e, "eliminate dead
# assignments + redundant loads". In 6.5.0b 250215 that drops loads that are needed: next_liner()
# in traffic.c went on with a pointer in a1 after a call that had changed a1.
AMI_CFLAGS   = -std=gnu99 -O2 -fbbb=abcfhilmnprsz0 -fomit-frame-pointer -m$(1) -msoft-float -noixemul $(WARN) \
               -Isrc -DBUILD_CPU=\"$(1)\" -MMD -MP
# __stkinit: what gives us the stack that __stack asks for; libnix leaves it out unless it is named
AMI_LDFLAGS  = -m$(1) -msoft-float -noixemul -Wl,-u,___stkinit

HOST_CORE := $(CORE:src/%.c=build/host/%.o) build/host/sintab.o $(HOST_LOOPS)

TESTS := maths matrix clip fill frames panel papi nav gps airspace visual approach atc traffic world plan ifr flight
.PHONY: all world fetch gazetteer test $(TESTS:%=test-%) test-amiga test-030 test-060 test-flights-030 test-flights-060 test-input bench shot shot-030 shot-060 run release test-icon clean
all: build/amifs-host build/test_core build/amifs.030 build/amifs.060 world build/sendkeys

$(SINTAB): tools/gen_sintab.py
	@mkdir -p $(dir $@)
	$(PYTHON) $< $@

# ---- Mac ----------------------------------------------------------------------
build/host/sintab.o: $(SINTAB)
	@mkdir -p $(dir $@)
	cc $(HOST_CFLAGS) -c -o $@ $<

build/host/%.o: src/%.c
	@mkdir -p $(dir $@)
	cc $(HOST_CFLAGS) -c -o $@ $<

build/host/test_%.o: tests/test_%.c
	@mkdir -p $(dir $@)
	cc $(HOST_CFLAGS) -c -o $@ $<

build/host/flights.o: tests/flights.c
	@mkdir -p $(dir $@)
	cc $(HOST_CFLAGS) -c -o $@ $<

build/flights-host: $(HOST_CORE) build/host/flights.o
	cc $(SANITIZE) -o $@ $^

build/amifs-host: $(HOST_CORE) $(HOST:src/%.c=build/host/%.o)
	cc $(SANITIZE) -o $@ $^ $(LIBZ)

build/test_core: $(HOST_CORE) build/host/test_core.o build/host/test_flight.o
	cc $(SANITIZE) -o $@ $^ -lm

# ---- Amiga --------------------------------------------------------------------
# Neither float routines nor 64-bit maths may come in from the libraries.
BAD_SYMS := \b_*(__(add|sub|mul|div|neg|cmp|eq|ne|lt|le|gt|ge|unord)[sd]f[23]|__float[a-z]*[sd]f|__fix[a-z]*[sd]f[a-z]*|__(mul|div|mod|udiv|umod)di3|MathIeee[A-Za-z]*Base)\b

# $(1) = 68030, $(2) = 030
define AMIGA_VERSION
OBJS_$(2) := $$(CORE:src/%.c=build/$(2)/%.o) $$(AMIGA_C:src/%.c=build/$(2)/%.o) \
             $$(AMIGA_S:src/%.s=build/$(2)/%.o) build/$(2)/sintab.o

build/$(2)/sintab.o: $$(SINTAB)
	@mkdir -p $$(dir $$@)
	$$(CC68) $$(call AMI_CFLAGS,$(1)) -c -o $$@ $$<

build/$(2)/%.o: src/%.c
	@mkdir -p $$(dir $$@)
	$$(CC68) $$(call AMI_CFLAGS,$(1)) -c -o $$@ $$<

build/$(2)/%.o: src/%.s
	@mkdir -p $$(dir $$@)
	$$(VASM) -Fhunk -m$(1) -quiet -I$$(NDK_INC) -o $$@ $$<

build/amifs.$(2): $$(OBJS_$(2))
	$$(CC68) $$(call AMI_LDFLAGS,$(1)) -s -Wl,-Map=$$@.map -o $$@ $$(OBJS_$(2))
	@if grep -Eo '$$(BAD_SYMS)' $$@.map | sort -u | grep .; then \
		echo "error: $$@ links the routines above"; rm -f $$@; exit 1; fi

build/$(2)/flights.o: tests/flights.c
	@mkdir -p $$(dir $$@)
	$$(CC68) $$(call AMI_CFLAGS,$(1)) -c -o $$@ $$<

# the very objects of the program, but for its screen, keys and clock
build/flights.$(2): $$(filter-out $$(AMIGA_C:src/%.c=build/$(2)/%.o),$$(OBJS_$(2))) build/$(2)/flights.o
	$$(CC68) $$(call AMI_LDFLAGS,$(1)) -Wl,-Map=$$@.map -o $$@ $$^
endef
$(eval $(call AMIGA_VERSION,68030,030))
$(eval $(call AMIGA_VERSION,68060,060))

# ---- scenery ------------------------------------------------------------------
WORLD := build/world/egpk.world
PLANS := build/world/egpk.plans
PACK  := $(WORLD) $(PLANS)
world: $(PACK)

fetch: ; tools/fetch.sh

# kept in git: only for a new edition of the country's AIP
COUNTRY := uk
gazetteer: .venv/ready
	tools/fetch.sh
	.venv/bin/python tools/gazetteer.py $(COUNTRY)

.venv/ready: tools/requirements.txt
	python3.11 -m venv .venv
	.venv/bin/pip install -q -r $<
	touch $@

$(WORLD): tools/make_world.py tools/mesh.py tools/airfield.py tools/apt.py tools/nav.py tools/approach.py tools/aixm.py tools/procedures.py tools/routes.py data/EGPK-routes.json tools/airspace.py tools/visual.py $(wildcard data/*/airspace.json data/*/visual.json data/*/lanes.json) tools/fetch.sh src/core/palette.h src/core/palette.c .venv/ready
	tools/fetch.sh
	.venv/bin/python -W ignore tools/make_world.py EGPK --also EGPF --out $@

$(PLANS): tools/make_plans.py tools/apt.py $(wildcard data/*/routes.json data/*/airspace.json data/*/gazetteer.json) tools/fetch.sh .venv/ready
	tools/fetch.sh
	.venv/bin/python tools/make_plans.py EGPK --out $@

# ---- tests --------------------------------------------------------------------
# each part fails if it has not finished in 60 seconds
test: $(TESTS:%=test-%)
$(TESTS:%=test-%): test-%: build/test_core $(PACK)
	$(GUARD) build/test_core $* 2>&1 | grep -v GuardMalloc; exit $${PIPESTATUS[0]}

build/frames.host: build/amifs-host
	build/amifs-host frames $@

build/world.host: build/amifs-host $(WORLD)
	build/amifs-host frames $@ $(WORLD)

test-amiga: test-030 test-060 test-flights-030 test-flights-060
test-030 test-060: test-%: build/amifs.% build/amifs-host build/frames.host build/world.host
	tests/run_amiga.sh 68$* build/amifs.$* frames

test-flights-030 test-flights-060: test-flights-%: build/flights.% build/flights-host $(WORLD)
	tests/run_flights.sh 68$* build/flights.$*

build/sendkeys build/icons: build/%: tests/%.c
	@mkdir -p $(dir $@)
	$(CC68) $(call AMI_CFLAGS,68030) -o $@ $<

test-input: build/amifs.030 build/sendkeys $(PACK)
	tests/run_input.sh

release: build/amifs.030 build/amifs.060 $(PACK)
	python3.11 tools/release.py $(VERSION)

test-icon: release build/sendkeys build/icons
	tests/run_icons.sh

bench: build/amifs.030 $(WORLD)
	tests/run_bench.sh

shot: shot-030 shot-060
shot-030 shot-060: shot-%: build/amifs.%
	tests/run_amiga.sh 68$* build/amifs.$* shot

run: build/amifs.030 build/amifs.060 $(PACK)
	rm -rf build/hd && mkdir -p build/hd/s
	cp build/amifs.$(CPU:68%=%) build/hd/amifs
	cp $(PACK) $(WORLD:.world=.nav) build/hd/
	printf 'amifs\n' > build/hd/s/startup-sequence
	AMIFS_CPU=$(CPU) AMIFS_PLAY=1 AIMATIC_FSUAE=$(CURDIR)/tests/fsuae.sh $(AIMATIC)/kit/run.sh a1200 build/hd

clean:
	rm -rf build

-include $(shell find build -name '*.d' 2>/dev/null)
