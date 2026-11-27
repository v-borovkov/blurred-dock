VERSION ?= 0.1.0
CC        = gcc
PREFIX   ?= /usr/local
BINDIR    = $(PREFIX)/bin
DATADIR   = $(PREFIX)/share/blurred_dock
APPDIR    = $(PREFIX)/share/applications

PKGS      = gtk4 gtk4-layer-shell-0 gio-unix-2.0 wayland-client
CFLAGS    = -Wall -O2 -DDATADIR=\"$(DATADIR)\" -Ibuild $(shell pkg-config --cflags $(PKGS))
LDFLAGS   = $(shell pkg-config --libs $(PKGS)) -lm
STRIP    ?= strip

SRC_DIR   = src
BUILD_DIR = build
TARGET    = $(BUILD_DIR)/blurred_dock

WLR_XML  := $(firstword $(wildcard \
            protocols/wlr-foreign-toplevel-management-unstable-v1.xml \
            /usr/share/wlr-protocols/unstable/wlr-foreign-toplevel-management-unstable-v1.xml \
            /usr/local/share/wlr-protocols/unstable/wlr-foreign-toplevel-management-unstable-v1.xml))

ifeq ($(WLR_XML),)
$(error Could not find wlr-foreign-toplevel-management-unstable-v1.xml)
endif

PROTO_H   = $(BUILD_DIR)/wlr-foreign-toplevel-management-unstable-v1-client-protocol.h
PROTO_C   = $(BUILD_DIR)/wlr-foreign-toplevel-management-unstable-v1-protocol.c
PROTO_O   = $(BUILD_DIR)/wlr-foreign-toplevel-management-unstable-v1-protocol.o

SRCS      = $(wildcard $(SRC_DIR)/*.c)
OBJS      = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS))

TEST_OBJS  := $(filter-out $(BUILD_DIR)/main.o, $(OBJS)) $(PROTO_O)
ASAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer -g

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(PROTO_H): $(WLR_XML) | $(BUILD_DIR)
	wayland-scanner client-header $< $@

$(PROTO_C): $(WLR_XML) | $(BUILD_DIR)
	wayland-scanner private-code $< $@

$(PROTO_O): $(PROTO_C) $(PROTO_H) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(SRC_DIR)/dock.h $(PROTO_H) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS) $(PROTO_O) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(OBJS) $(PROTO_O) -o $(TARGET) $(LDFLAGS)
	$(STRIP) --strip-unneeded $(TARGET)

sanitize: CFLAGS = -Wall -O1 -g -DDATADIR=\"$(DATADIR)\" -Ibuild $(shell pkg-config --cflags $(PKGS)) $(ASAN_FLAGS)
sanitize: LDFLAGS += $(ASAN_FLAGS)
sanitize: STRIP = true
sanitize: clean $(TARGET) $(BUILD_DIR)/test_runner

$(BUILD_DIR)/test_runner: tests/test_main.c $(TEST_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) $^ -o $@ $(LDFLAGS) $(ASAN_FLAGS)

test: $(BUILD_DIR)/test_runner
	@if command -v xvfb-run >/dev/null 2>&1; then \
		GTK_A11Y=none LSAN_OPTIONS=suppressions=tests/lsan.supp xvfb-run -a -s "-screen 0 1280x800x24" ./$(BUILD_DIR)/test_runner --verbose; \
	else \
		GTK_A11Y=none LSAN_OPTIONS=suppressions=tests/lsan.supp ./$(BUILD_DIR)/test_runner --verbose; \
	fi

run: $(TARGET)
	GTK_A11Y=none ./$(TARGET)

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(BINDIR)/blurred_dock
	install -Dm644 src/dock.css $(DESTDIR)$(DATADIR)/dock.css
	install -Dm644 blurred_dock.desktop $(DESTDIR)$(APPDIR)/blurred_dock.desktop

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all sanitize test run install clean