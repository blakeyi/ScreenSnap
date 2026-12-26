# ScreenSnap - MinGW-w64 Makefile
CXX      ?= g++
WINDRES  ?= windres
TARGET   := ScreenSnap.exe
RES_OBJ  := resources.o

SRCS := \
	src/main.cpp \
	src/app.cpp \
	src/config.cpp \
	src/i18n.cpp \
	src/util.cpp \
	src/capture.cpp \
	src/region_overlay.cpp \
	src/editor.cpp \
	src/tasks.cpp \
	src/pin.cpp \
	src/history.cpp \
	src/history_window.cpp \
	src/hotkeys.cpp \
	src/tray.cpp \
	src/main_window.cpp

HEADERS := $(wildcard src/*.h)
RC_SRCS := resources.rc app.manifest $(wildcard res/icons/*.png) res/ScreenSnap.ico

CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter \
	-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000000 \
	-municode -ffunction-sections -fdata-sections
LDFLAGS  := -municode -mwindows -static -static-libgcc -static-libstdc++ \
	-Wl,--gc-sections
LIBS     := -lgdiplus -ldwmapi -lcomctl32 -lshell32 -lole32 -loleaut32 \
	-lcomdlg32 -ladvapi32 -luuid -lmsimg32 -lshlwapi -lgdi32 -luser32 -lkernel32

.PHONY: all clean

all: $(TARGET)

$(RES_OBJ): $(RC_SRCS)
	$(WINDRES) -I. -O coff $< -o $@

$(TARGET): $(SRCS) $(HEADERS) $(RES_OBJ)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(SRCS) $(RES_OBJ) $(LIBS) -o $(TARGET)
	@echo Built $(TARGET)

clean:
	-cmd /c "if exist ScreenSnap.exe del /q ScreenSnap.exe" 2>/dev/null || rm -f ScreenSnap.exe
	-rm -f resources.o
