# osci vst(i): osci as an instrument. This file is for Linux; ../CMakeLists.txt builds it for the others.
OSCI = $(abspath ..)
VST3_SDK ?= $(HOME)/external/vst3sdk
VST3_DIR ?= $(HOME)/.vst3/vst3
PKGS = epoxy cairo freetype2 fontconfig x11
SDK = base/source/baseiids base/source/fbuffer base/source/fdebug base/source/fobject base/source/fstreamer \
	base/source/fstring base/source/updatehandler base/source/timer base/thread/source/flock pluginterfaces/base/conststringtable \
	pluginterfaces/base/coreiids pluginterfaces/base/funknown pluginterfaces/base/ustring \
	public.sdk/source/common/commoniids public.sdk/source/common/pluginview public.sdk/source/main/linuxmain \
	public.sdk/source/main/moduleinit public.sdk/source/main/pluginfactory public.sdk/source/vst/vstbus public.sdk/source/vst/vstcomponentbase \
	public.sdk/source/vst/vstinitiids public.sdk/source/vst/vstparameters public.sdk/source/vst/vstsinglecomponenteffect
CORE = tap crt panel platform recorder scope caption font shape generator pong wire typed morph glb tracer
OBJ = $(SDK:%=build/sdk/%.o) $(CORE:%=build/osci/%.o) build/osci/window_x11.o build/osci/draws.o build/engine.o build/probe.o build/graphs.o build/pages.o build/organ.o build/drum.o build/builtin.o build/vsti.o
EXTRA =
FLAGS = -O3 -g $(EXTRA) -std=c++20 -fPIC -fvisibility=hidden -DRELEASE=1 -DNDEBUG -I$(VST3_SDK) -Isrc -Ithird -I$(OSCI)/src -I$(OSCI)/vst $$(pkg-config --cflags $(PKGS))
WARN = -Wall -Wextra -Wno-missing-field-initializers
ARCH := $(shell uname -m)-linux
SO = build/oscivsti.vst3/Contents/$(ARCH)/oscivsti.so
HEAD = $(wildcard src/*.h $(OSCI)/src/*.h $(OSCI)/vst/*.h) Makefile

$(SO): $(OBJ)
	@mkdir -p $(@D)
	$(CXX) -shared $(EXTRA) -Wl,-z,nodelete -Wl,--version-script=$(OSCI)/vst/exports.map -Wl,--no-undefined -o $@ $^ $$(pkg-config --libs $(PKGS)) -pthread -ldl

build/sdk/%.o: $(VST3_SDK)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -w -c -o $@ $<
build/osci/font.o: FLAGS += -DFONTS='"$(OSCI)/fonts"'
build/osci/window_x11.o build/osci/draws.o: build/osci/%.o: $(OSCI)/vst/%.cpp $(HEAD)
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(WARN) -c -o $@ $<
build/osci/%.o: $(OSCI)/src/%.cpp $(HEAD)
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(WARN) -ffast-math -fno-finite-math-only -c -o $@ $<
build/%.o: src/%.cpp $(HEAD)
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(WARN) -c -o $@ $<

install: $(SO)
	install -Dm755 $(SO) $(VST3_DIR)/oscivsti.vst3/Contents/$(ARCH)/oscivsti.so
clean:
	rm -rf build
.PHONY: install clean test

# Silent, and without a window.
TEST = $(CORE:%=build/osci/%.o) build/engine.o build/probe.o build/graphs.o build/pages.o build/organ.o build/drum.o build/builtin.o
build/engine_test: test/engine_test.cpp $(TEST)
	$(CXX) $(FLAGS) $(WARN) -o $@ $^ $$(pkg-config --libs $(PKGS)) -pthread -ldl
build/builtin_test: test/builtin_test.cpp build/organ.o build/drum.o build/builtin.o
	$(CXX) $(FLAGS) $(WARN) -o $@ $^ -pthread
test: build/builtin_test build/engine_test
	build/builtin_test
	env -u DISPLAY -u WAYLAND_DISPLAY build/engine_test
build/host: test/host.cpp
	$(CXX) -std=c++20 -O1 -g -DRELEASE=1 -I$(VST3_SDK) -w -o $@ $< $(addprefix $(VST3_SDK)/,public.sdk/source/common/memorystream.cpp public.sdk/source/vst/hosting/eventlist.cpp \
	  public.sdk/source/vst/hosting/parameterchanges.cpp pluginterfaces/base/funknown.cpp pluginterfaces/base/coreiids.cpp public.sdk/source/vst/vstinitiids.cpp public.sdk/source/common/commoniids.cpp public.sdk/source/common/pluginview.cpp base/source/fobject.cpp base/source/updatehandler.cpp base/source/fdebug.cpp base/source/baseiids.cpp base/source/fstring.cpp base/source/fbuffer.cpp base/thread/source/flock.cpp pluginterfaces/base/ustring.cpp pluginterfaces/base/conststringtable.cpp) -lX11 -ldl -pthread
