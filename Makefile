# Makefile for gtest2pdf
#
# Target platform: Linux (Ubuntu 24.04 or later) ONLY.
# Builds a C++20 command-line tool that reads a googletest run's textual
# output and produces a PDF report.

# ---------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------

TARGET      := gtest2pdf
SRC         := main.cpp
CXX         := g++
CXXSTD      := -std=c++20
CXXFLAGS    ?= -O2 -Wall -Wextra -Wpedantic -march=native
LDFLAGS     ?=

# Default install location for locally-built binaries on Ubuntu.
PREFIX      ?= /usr/local
BINDIR      := $(PREFIX)/bin
INSTALL     := install

# ---------------------------------------------------------------------------
# Targets
# ---------------------------------------------------------------------------

.PHONY: all build clean install uninstall help

all: build

build: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXSTD) $(CXXFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(TARGET)

install:
	$(INSTALL) -d $(DESTDIR)$(BINDIR)
	$(INSTALL) -m 0755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)
	@echo "Installed $(TARGET) to $(DESTDIR)$(BINDIR)/$(TARGET)"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET)
	@echo "Removed $(DESTDIR)$(BINDIR)/$(TARGET)"

help:
	@echo "gtest2pdf Makefile - available targets:"
	@echo "  make            Build the $(TARGET) binary (same as 'make build')"
	@echo "  make build      Compile $(SRC) into ./$(TARGET)"
	@echo "  make clean      Remove build artifacts (./$(TARGET))"
	@echo "  make install    Install $(TARGET) to \$$(BINDIR) (default: $(BINDIR))"
	@echo "                  Override with: make install PREFIX=/some/prefix"
	@echo "                  Typically run as: sudo make install"
	@echo "  make uninstall  Remove the installed binary from \$$(BINDIR)"
	@echo "                  Typically run as: sudo make uninstall"
	@echo "  make help       Show this help message"
	@echo ""
	@echo "Usage after install:"
	@echo "  $(TARGET) <gtest_output_file> [output_pdf_file] [comment]"

