BRISA_OS_DIR ?= ../../os
OS_BUILD     ?= $(BRISA_OS_DIR)/build
BUILD_DIR    ?= build

MUSL_CXX := REALGCC=g++ musl-gcc
CXXFLAGS := -std=c++17 -fno-exceptions -fno-rtti -nostdinc++ -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections

INC_FLAGS := -isystem $(OS_BUILD)/uapi \
             -isystem $(OS_BUILD)/freetype/include \
             -isystem $(OS_BUILD)/harfbuzz/include \
             -isystem $(OS_BUILD)/imagelibs/include \
             -isystem $(OS_BUILD)/wayland/include \
             -isystem $(OS_BUILD)/protocols \
             -isystem $(OS_BUILD)/xkbcommon/include \
             -I$(BRISA_OS_DIR)/src/gfx \
             -I$(BRISA_OS_DIR)/src/ui \
             -Isrc

GFX_OBJS := $(BUILD_DIR)/gfx_canvas.o $(BUILD_DIR)/gfx_text.o $(BUILD_DIR)/gfx_image.o
LIBS     := $(OS_BUILD)/libui.a \
            $(GFX_OBJS) \
            $(OS_BUILD)/protocols/libwl_protocols.a \
            $(OS_BUILD)/wayland/lib/libwayland-client.a \
            $(OS_BUILD)/wayland/lib/libffi.a \
            $(OS_BUILD)/xkbcommon/lib/libxkbcommon.a \
            $(OS_BUILD)/freetype/lib/libfreetype.a \
            $(OS_BUILD)/harfbuzz/lib/libharfbuzz.a \
            $(OS_BUILD)/imagelibs/lib/libplutosvg.a \
            $(OS_BUILD)/imagelibs/lib/libplutovg.a \
            $(OS_BUILD)/imagelibs/lib/libpng.a \
            $(OS_BUILD)/imagelibs/lib/libz.a \
            $(OS_BUILD)/imagelibs/lib/libjpeg.a \
            -lm

SRCS := src/vt.cpp src/pty.cpp src/term_widget.cpp src/main.cpp
OBJS := $(BUILD_DIR)/vt.o $(BUILD_DIR)/pty.o $(BUILD_DIR)/term_widget.o $(BUILD_DIR)/main.o

.PHONY: all unit-test check install clean

all: $(BUILD_DIR)/bterm

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/gfx_%.o: $(BRISA_OS_DIR)/src/gfx/%.cpp | $(BUILD_DIR)
	$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.cpp | $(BUILD_DIR)
	$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

$(BUILD_DIR)/bterm: $(OBJS) $(GFX_OBJS) $(OS_BUILD)/libui.a
	$(MUSL_CXX) -static $(CXXFLAGS) -Wl,--gc-sections $(OBJS) $(LIBS) -o $@

install: all
	mkdir -p $(DESTDIR)/bin $(DESTDIR)/usr/share/apps
	cp $(BUILD_DIR)/bterm $(DESTDIR)/bin/bterm
	chmod 0755 $(DESTDIR)/bin/bterm
	cp share/apps/terminal.app $(DESTDIR)/usr/share/apps/terminal.app
	chmod 0644 $(DESTDIR)/usr/share/apps/terminal.app

unit-test: $(BUILD_DIR)/test_terminal
	$(abspath $(BUILD_DIR))/test_terminal

$(BUILD_DIR)/test_terminal: tests/test_terminal.cpp $(BUILD_DIR)/vt.o $(BUILD_DIR)/pty.o $(BUILD_DIR)/term_widget.o $(GFX_OBJS) $(OS_BUILD)/libui.a | $(BUILD_DIR)
	$(MUSL_CXX) -static $(CXXFLAGS) -Wl,--gc-sections $(INC_FLAGS) \
		tests/test_terminal.cpp $(BUILD_DIR)/vt.o $(BUILD_DIR)/pty.o $(BUILD_DIR)/term_widget.o \
		$(LIBS) -o $@

check:
	for f in $(SRCS) tests/test_terminal.cpp; do \
		$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c "$$f" -o /dev/null || exit 1; \
	done

clean:
	rm -rf $(BUILD_DIR)
