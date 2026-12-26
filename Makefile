# ScreenSnap - MinGW-w64 Makefile
CXX      ?= g++
WINDRES  ?= windres
OBJCOPY  ?= objcopy
TARGET   := build/ScreenSnap.exe
PORTABLE := dist/ScreenSnap.exe
RES_OBJ  := build/obj/resources.o
SHELL := cmd.exe
.SHELLFLAGS := /D /C

MODULES := capture editor recording ui
SRCS := $(wildcard src/*.cpp $(addsuffix /*.cpp,$(addprefix src/,$(MODULES))))
OBJS := $(patsubst src/%.cpp,build/obj/%.o,$(SRCS))
OBJ_DIRS := build/obj $(addprefix build/obj/,$(MODULES))
TEST_OBJS := $(filter-out build/obj/main.o,$(OBJS)) build/obj/tests.o
RC_SRCS := res/resources.rc src/resource.h res/app.manifest $(wildcard res/icons/*.png) res/ScreenSnap.ico

CXXFLAGS := -Isrc -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter \
	-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000000 \
	-municode -ffunction-sections -fdata-sections
LDFLAGS  := -municode -mwindows -static -static-libgcc -static-libstdc++ \
	-Wl,--gc-sections
LIBS     := -lgdiplus -ldwmapi -lcomctl32 -lshell32 -lole32 -loleaut32 \
	-lcomdlg32 -ladvapi32 -luuid -lmsimg32 -lshlwapi -lgdi32 -luser32 -lkernel32 \
	-lwindowscodecs -lmfuuid -ld3d11 -ldxgi -lwtsapi32

.PHONY: all release clean test media-test

all: $(TARGET)

release: $(PORTABLE)

build/obj:
	if not exist build\obj mkdir build\obj

$(addprefix build/obj/,$(MODULES)): | build/obj
	if not exist $(subst /,\,$@) mkdir $(subst /,\,$@)

dist:
	if not exist dist mkdir dist

$(RES_OBJ): $(RC_SRCS) | build/obj
	$(WINDRES) -I. -O coff $< -o $@

build/obj/%.o: src/%.cpp Makefile | $(OBJ_DIRS)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(TARGET): $(OBJS) $(RES_OBJ)
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@

$(PORTABLE): $(TARGET) | dist
	$(OBJCOPY) --strip-all $< $@

build/obj/tests.o: tests/tests.cpp Makefile | build/obj
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

build/tests.exe: $(TEST_OBJS) $(RES_OBJ)
	$(CXX) $(LDFLAGS) -mconsole $^ $(LIBS) -o $@

build/media.exe: tests/media.cpp build/obj/recording/recording_writer.o build/obj/recording/frame_source.o
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -mconsole $^ $(LIBS) -lmfplat -lmfreadwrite -o $@

media-test: build/media.exe
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1 -Media

test: build/tests.exe
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1

CLEAN_DIRS := $(addprefix clean-,$(OBJ_DIRS))
.PHONY: $(CLEAN_DIRS)
$(CLEAN_DIRS): clean-%:
	if exist $(subst /,\,$*)\*.o del /q $(subst /,\,$*)\*.o
	if exist $(subst /,\,$*)\*.d del /q $(subst /,\,$*)\*.d

clean: $(CLEAN_DIRS)
	if exist build\ScreenSnap.exe del /q build\ScreenSnap.exe
	if exist build\tests.exe del /q build\tests.exe
	if exist build\media.exe del /q build\media.exe

-include $(OBJS:.o=.d) build/obj/tests.d
