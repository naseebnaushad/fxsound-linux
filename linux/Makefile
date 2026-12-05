# FxSound for Linux - build for the DSP library and the PipeWire engine.
#
#   make              build everything in build/
#   make -k dsp       while porting: show every DSP compile error

ROOT    := ..
BUILD   := build
DSP     := $(ROOT)/dsp
CC      ?= gcc
CXX     ?= g++

# The DSP is legacy code with many harmless warnings; -w keeps output readable.
# FXSOUND_LLP64 gives the DSP Windows' 32-bit `long` on LP64 targets. A 32-bit
# build (long is already 32 bits) is made with LLP64_DEF= for verification.
LLP64_DEF ?= -DFXSOUND_LLP64
DSP_DEFS  := -DPT_NON_MFC -DDSPSOFT_TARGET -DPT_DSP_BUILD=PT_DSP_DFX -DNDEBUG -DFXSOUND_LINUX $(LLP64_DEF)
DSP_INCS  := -Icompat -I$(BUILD)/caseinc -I$(DSP)/ptutil/include -I$(DSP)/include -I$(ROOT)/audiopassthru/include
DSP_OPT   ?= -O2
DSP_FLAGS := $(DSP_OPT) -fPIC -w -fno-strict-aliasing -fsigned-char -include compat/windows.h $(DSP_DEFS) $(DSP_INCS)

DSP_SRCS   := $(shell cat dsp-sources.txt)
DSP_OBJS   := $(patsubst %,$(BUILD)/dsp/%.o,$(DSP_SRCS))
# Portable math helpers the DSP links against from the Windows passthru tree.
APT_SRCS   := src/MTH/MthUtil.cpp src/MTH/Mthfreq.cpp src/MTH/MthBuffer.cpp
APT_OBJS   := $(patsubst %,$(BUILD)/apt/%.o,$(APT_SRCS))
COMPAT_OBJS := $(BUILD)/compat/winshim.o $(BUILD)/compat/slout_linux.o $(BUILD)/compat/ptutil_linux.o
CASEINC    := $(BUILD)/caseinc/.stamp

PW_CFLAGS := $(shell pkg-config --cflags libpipewire-0.3)
PW_LIBS   := $(shell pkg-config --libs libpipewire-0.3)
APP_FLAGS := -std=gnu++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -fPIC -Iaudiopassthru -I$(DSP)/include $(PW_CFLAGS)

all: dsp passthru $(BUILD)/fxsound-cli gui

# ---- GUI (JUCE) ---------------------------------------------------------------
# JUCE 9.0.6 (the version that generated fxsound/JuceLibraryCode). Override with
#   make JUCE_DIR=/path/to/JUCE
JUCE_DIR  ?= $(ROOT)/../JUCE
APP       := $(ROOT)/fxsound
GUI_PKGS  := freetype2 fontconfig x11 xext xinerama xrandr xcursor xrender gl egl libcurl
GUI_DEFS  := -DLINUX=1 -DNDEBUG=1 -DJUCE_WEB_BROWSER=0 -DJUCE_USE_CURL=1 -DJUCE_LOAD_CURL_SYMBOLS_LAZILY=1 \
             -DJUCE_DISPLAY_SPLASH_SCREEN=0 -DFXSOUND_LINUX=1
GUI_INCS  := -Iaudiopassthru -I$(DSP)/include -Igui -I$(APP)/Source/GUI -I$(APP)/JuceLibraryCode -I$(JUCE_DIR)/modules
GUI_FLAGS := -std=gnu++17 -O2 -g -fPIC -pthread -MMD -MP -Wno-deprecated-declarations $(GUI_DEFS) $(GUI_INCS) \
             $(shell pkg-config --cflags $(GUI_PKGS) 2>/dev/null)
GUI_LIBS  := $(shell pkg-config --libs $(GUI_PKGS) 2>/dev/null) -ldl -lpthread -lrt

# Same file set as FxSound.jucer (MainComponent.cpp is not compiled upstream).
APP_SRCS  := $(filter-out %/MainComponent.cpp,$(shell find $(APP)/Source -name '*.cpp'))
JUCE_SRCS := $(filter-out %.mm,$(wildcard $(APP)/JuceLibraryCode/*.cpp $(APP)/JuceLibraryCode/*.c))
GUI_OBJS  := $(patsubst $(APP)/%,$(BUILD)/gui/%.o,$(APP_SRCS) $(JUCE_SRCS)) \
             $(patsubst gui/%.cpp,$(BUILD)/guilinux/%.o,$(wildcard gui/*.cpp))

gui: $(BUILD)/FxSound

# Header dependencies of the GUI objects (written by -MMD).
-include $(GUI_OBJS:.o=.d)

$(BUILD)/FxSound: $(GUI_OBJS) $(BUILD)/libfxpassthru.a $(BUILD)/libdfxdsp.a
	$(CXX) -o $@ $^ $(GUI_LIBS) $(PW_LIBS)

$(BUILD)/gui/%.cpp.o: $(APP)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(GUI_FLAGS) -c $< -o $@

$(BUILD)/gui/%.c.o: $(APP)/%.c
	@mkdir -p $(dir $@)
	$(CC) -O2 -fPIC $(GUI_DEFS) $(GUI_INCS) -c $< -o $@

$(BUILD)/guilinux/%.o: gui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(GUI_FLAGS) -c $< -o $@

dsp: $(BUILD)/libdfxdsp.a

passthru: $(BUILD)/libfxpassthru.a

$(BUILD)/libfxpassthru.a: $(BUILD)/audiopassthru/AudioPassthruLinux.o
	rm -f $@
	ar rcs $@ $^

# Engine and GUI code use the native LP64 data model (no FXSOUND_LLP64).
$(BUILD)/audiopassthru/%.o: audiopassthru/%.cpp audiopassthru/AudioPassthru.h
	@mkdir -p $(dir $@)
	$(CXX) $(APP_FLAGS) -c $< -o $@

$(BUILD)/cli/%.o: cli/%.cpp audiopassthru/AudioPassthru.h
	@mkdir -p $(dir $@)
	$(CXX) $(APP_FLAGS) -c $< -o $@

$(BUILD)/fxsound-cli: $(BUILD)/cli/fxsound_cli.o $(BUILD)/libfxpassthru.a $(BUILD)/libdfxdsp.a
	$(CXX) -o $@ $^ $(PW_LIBS) -lpthread

$(CASEINC): tools/gen-caseinc.sh
	tools/gen-caseinc.sh $(BUILD)/caseinc $(DSP) $(ROOT)/audiopassthru/include
	@touch $@

$(BUILD)/libdfxdsp.a: $(DSP_OBJS) $(APT_OBJS) $(COMPAT_OBJS)
	rm -f $@
	ar rcs $@ $^

$(BUILD)/dsp/%.c.o: $(DSP)/%.c $(CASEINC) compat/windows.h
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 $(DSP_FLAGS) -c $< -o $@

$(BUILD)/dsp/%.cpp.o: $(DSP)/%.cpp $(CASEINC) compat/windows.h
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++17 $(DSP_FLAGS) -c $< -o $@

$(BUILD)/apt/%.cpp.o: $(ROOT)/audiopassthru/%.cpp $(CASEINC) compat/windows.h
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++17 $(DSP_FLAGS) -c $< -o $@

$(BUILD)/compat/%.o: compat/%.cpp compat/windows.h $(CASEINC)
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++17 -O2 -fPIC -Wall -Wno-write-strings -Wno-unused-function $(DSP_DEFS) $(DSP_INCS) -c $< -o $@

# ---- Runnable tree and install --------------------------------------------------
# The app loads factory presets from ./Factsoft and fonts from the directory of
# its executable (Main.cpp makes that the working directory), as on Windows.
RES   := $(ROOT)/Installer/Resources
STAGE := $(BUILD)/stage

stage: $(BUILD)/FxSound $(BUILD)/fxsound-cli
	rm -rf $(STAGE)
	mkdir -p $(STAGE)/Factsoft
	cp $(BUILD)/FxSound $(BUILD)/fxsound-cli $(STAGE)/
	cp $(RES)/Factsoft/*.fac $(STAGE)/Factsoft/
	cp $(RES)/Fonts/*.ttf $(STAGE)/

PREFIX  ?= /usr/local
DESTDIR ?=
APPDIR  := $(PREFIX)/lib/fxsound

install: stage
	install -d $(DESTDIR)$(APPDIR)/Factsoft $(DESTDIR)$(PREFIX)/bin \
	           $(DESTDIR)$(PREFIX)/share/applications $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps
	install -m755 $(STAGE)/FxSound $(STAGE)/fxsound-cli $(DESTDIR)$(APPDIR)/
	install -m644 $(STAGE)/*.ttf $(DESTDIR)$(APPDIR)/
	install -m644 $(STAGE)/Factsoft/*.fac $(DESTDIR)$(APPDIR)/Factsoft/
	ln -sf $(APPDIR)/FxSound $(DESTDIR)$(PREFIX)/bin/fxsound
	ln -sf $(APPDIR)/fxsound-cli $(DESTDIR)$(PREFIX)/bin/fxsound-cli
	install -m644 packaging/fxsound.desktop $(DESTDIR)$(PREFIX)/share/applications/fxsound.desktop
	install -m644 $(APP)/Images/logo-blue.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/fxsound.svg

uninstall:
	rm -rf $(DESTDIR)$(APPDIR)
	rm -f $(DESTDIR)$(PREFIX)/bin/fxsound $(DESTDIR)$(PREFIX)/bin/fxsound-cli \
	      $(DESTDIR)$(PREFIX)/share/applications/fxsound.desktop \
	      $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/fxsound.svg

test: $(BUILD)/dsp_smoke
	XDG_CONFIG_HOME=$(abspath $(BUILD))/test-config $(BUILD)/dsp_smoke $(ROOT)/Installer/Resources/Factsoft/1.fac

$(BUILD)/dfx_process: tools/dfx_process.cpp $(BUILD)/libdfxdsp.a
	$(CXX) -std=gnu++17 -O2 -I$(DSP)/include $< $(BUILD)/libdfxdsp.a -o $@

$(BUILD)/dsp_smoke: tests/dsp_smoke.cpp $(BUILD)/libdfxdsp.a
	$(CXX) -std=gnu++17 -O1 -g -I$(DSP)/include $< $(BUILD)/libdfxdsp.a -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all dsp passthru gui stage install uninstall test clean
