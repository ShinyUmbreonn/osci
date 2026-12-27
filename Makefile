PREFIX ?= $(HOME)/.local
PKGS = sdl3 epoxy cairo freetype2 fontconfig libpipewire-0.3 sndfile
CXXFLAGS ?= -O3 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -ffast-math -fno-finite-math-only
SRC = $(wildcard src/*.cpp)
OBJ = $(SRC:src/%.cpp=build/%.o)

osci: $(OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $$(pkg-config --libs $(PKGS))

build/%.o: src/%.cpp $(wildcard src/*.h) Makefile
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $$(pkg-config --cflags $(PKGS)) -c -o $@ $<

build/font.o build/vst/font.o: CXXFLAGS += -DFONTS='"$(CURDIR)/fonts"'
build/vst/font.o: VFLAGS += -DFONTS='"$(CURDIR)/fonts"'
build/font.o build/vst/font.o: $(wildcard fonts/*.ttf)

install: osci
	install -Dm755 osci $(DESTDIR)$(PREFIX)/bin/osci
	install -Dm644 osci.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/osci.svg
	install -d $(DESTDIR)$(PREFIX)/share/applications
	sed 's|@BIN@|$(PREFIX)/bin/osci|' osci.desktop.in > $(DESTDIR)$(PREFIX)/share/applications/osci.desktop

# VST3 plug-in. Needs Steinberg's SDK (sources only).
ARCH ?= $(shell uname -m)
VST3_SDK ?= $(HOME)/external/vst3sdk
VST3_DIR ?= $(HOME)/.vst3/vst3
VPKGS = epoxy cairo freetype2 fontconfig x11
VSDK = base/source/baseiids base/source/fbuffer base/source/fdebug base/source/fobject base/source/fstreamer \
	base/source/fstring base/source/updatehandler base/source/timer base/thread/source/flock pluginterfaces/base/conststringtable \
	pluginterfaces/base/coreiids pluginterfaces/base/funknown pluginterfaces/base/ustring \
	public.sdk/source/common/commoniids public.sdk/source/common/pluginview public.sdk/source/main/linuxmain \
	public.sdk/source/main/moduleinit public.sdk/source/main/pluginfactory public.sdk/source/vst/vstbus public.sdk/source/vst/vstcomponentbase \
	public.sdk/source/vst/vstinitiids public.sdk/source/vst/vstparameters public.sdk/source/vst/vstsinglecomponenteffect
VOBJ = $(VSDK:%=build/vst/sdk/%.o) $(patsubst %,build/vst/%.o,tap crt panel platform recorder scope caption font shape generator pong wire typed morph glb tracer osci_vst draws window_x11)
VFLAGS = -O3 -g -std=c++20 -fPIC -fvisibility=hidden -DRELEASE=1 -DNDEBUG -I$(VST3_SDK)

vst3: build/osci.vst3/Contents/$(ARCH)-linux/osci.so

build/osci.vst3/Contents/$(ARCH)-linux/osci.so: $(VOBJ)
	@mkdir -p $(@D)
	$(CXX) -shared -Wl,-z,nodelete -Wl,--version-script=vst/exports.map -Wl,--no-undefined -o $@ $^ $$(pkg-config --libs $(VPKGS)) -pthread

build/vst/sdk/%.o: $(VST3_SDK)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(VFLAGS) -w -c -o $@ $<

build/vst/%.o: src/%.cpp $(wildcard src/*.h) Makefile
	@mkdir -p $(@D)
	$(CXX) $(VFLAGS) -Wall -Wextra -Wno-missing-field-initializers -ffast-math -fno-finite-math-only $$(pkg-config --cflags $(VPKGS)) -c -o $@ $<

build/vst/%.o: vst/%.cpp $(wildcard src/*.h) $(wildcard vst/*.h) Makefile
	@mkdir -p $(@D)
	$(CXX) $(VFLAGS) -Wall -Wextra -Wno-missing-field-initializers -Isrc $$(pkg-config --cflags $(VPKGS)) -c -o $@ $<

install-vst3: vst3
	install -Dm755 build/osci.vst3/Contents/$(ARCH)-linux/osci.so $(VST3_DIR)/osci.vst3/Contents/$(ARCH)-linux/osci.so

uninstall:
	rm -f $(PREFIX)/bin/osci $(PREFIX)/share/applications/osci.desktop $(PREFIX)/share/icons/hicolor/scalable/apps/osci.svg

clean:
	rm -rf build osci

.PHONY: vst3 install-vst3 install uninstall clean
