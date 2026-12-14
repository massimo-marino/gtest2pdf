# gtest2pdf - Makefile (Linux, Ubuntu 24.04 or later)
#
#   make            build build/gtest2pdf
#   make help       list every target and variable
#
# C++26 needs GCC 14 or newer (-std=c++26) -- on Ubuntu 24.04: sudo apt install g++-14.
# The compiler is picked automatically (g++-15, g++-14, then g++); override with CXX=...

NAME      := gtest2pdf
BUILD_DIR ?= build
OBJ_DIR   := $(BUILD_DIR)/obj
TARGET    := $(BUILD_DIR)/$(NAME)

# Installation (GNU conventions; /usr/local is the default place for locally built software).
PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DESTDIR ?=

# Pick the newest g++ available unless the user (or environment) already chose a compiler.
ifeq ($(origin CXX),default)
CXX := $(firstword $(foreach c,g++-15 g++-14,$(if $(shell command -v $(c) 2>/dev/null),$(c))) g++)
endif

# Newest language mode the compiler accepts: -std=c++26, else -std=c++2c.
CXX_STD := $(firstword $(foreach s,c++26 c++2c,$(if $(shell echo 'int main(){}' | $(CXX) -std=$(s) -x c++ -fsyntax-only - 2>/dev/null && echo ok),$(s))))

CXXFLAGS ?= -O2
CXXFLAGS += -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
CPPFLAGS += -MMD -MP

SRCS := $(wildcard src/*.cpp)
OBJS := $(patsubst src/%.cpp,$(OBJ_DIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

SAMPLES := $(wildcard samples/*.log)

.DEFAULT_GOAL := all
.PHONY: all strip clean install uninstall check help

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(LDFLAGS) $^ -o $@

$(OBJ_DIR)/%.o: src/%.cpp | check-compiler
	@mkdir -p $(dir $@)
	$(CXX) -std=$(CXX_STD) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

.PHONY: check-compiler
check-compiler:
	@if [ -z "$(CXX_STD)" ]; then \
	  echo "error: '$(CXX)' does not support C++26 (-std=c++26 / -std=c++2c)." >&2; \
	  echo "       Ubuntu 24.04 ships GCC 13 by default; install a newer one:" >&2; \
	  echo "         sudo apt install g++-14" >&2; \
	  echo "       then run 'make' again (g++-14 is picked up automatically) or 'make CXX=g++-14'." >&2; \
	  exit 1; \
	fi

# Remove symbols from the built executable (build/gtest2pdf) to make it smaller.
strip: $(TARGET)
	strip --strip-unneeded $(TARGET)

clean:
	rm -rf $(BUILD_DIR)

install: $(TARGET)
	install -D -m 0755 $(TARGET) $(DESTDIR)$(BINDIR)/$(NAME)
	@echo "installed $(DESTDIR)$(BINDIR)/$(NAME)"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(NAME)
	@echo "removed $(DESTDIR)$(BINDIR)/$(NAME)"

# Smoke test: convert every sample log in both orientations and check the PDF header.
check: $(TARGET)
	@mkdir -p $(BUILD_DIR)/check
	@set -e; for f in $(SAMPLES); do \
	  for o in portrait landscape; do \
	    out=$(BUILD_DIR)/check/$$(basename $$f .log)-$$o.pdf; \
	    $(TARGET) $$f $$out --orientation $$o "make check"; \
	    head -c 8 $$out | grep -q '^%PDF-1.4' || { echo "FAIL: $$out is not a PDF 1.4 file"; exit 1; }; \
	    echo "ok   $$out"; \
	  done; \
	done

help:
	@echo "gtest2pdf - build targets"
	@echo ""
	@echo "  make [all]       build $(TARGET)"
	@echo "  make strip       build, then strip symbols from $(TARGET)"
	@echo "  make clean       delete the $(BUILD_DIR)/ directory (objects and binary)"
	@echo "  make install     install the binary to \$$(DESTDIR)\$$(BINDIR)  [$(BINDIR)]"
	@echo "                   (needs root for the default location: sudo make install)"
	@echo "  make uninstall   remove the installed binary"
	@echo "  make check       convert the logs in samples/ and sanity-check the PDFs"
	@echo "  make help        show this text"
	@echo ""
	@echo "variables (override on the command line, e.g. make PREFIX=\$$HOME/.local install):"
	@echo "  PREFIX=$(PREFIX)    BINDIR=$(BINDIR)    DESTDIR=$(DESTDIR)"
	@echo "  BUILD_DIR=$(BUILD_DIR)    CXX=$(CXX)    (language mode: -std=$(CXX_STD))"
	@echo "  CXXFLAGS=$(CXXFLAGS)"

-include $(DEPS)
