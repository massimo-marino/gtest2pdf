# Makefile for gtest2pdf (Linux Ubuntu 24.04+)

TARGET   := gtest2pdf
SRC_DIR  := src
BUILD_DIR := build
OBJ_DIR  := $(BUILD_DIR)/obj
BIN      := $(BUILD_DIR)/$(TARGET)

PREFIX   ?= /usr/local
BINDIR   ?= $(PREFIX)/bin
INSTALL  ?= install
STRIP    ?= strip

CXX      ?= g++
ifeq ($(origin CXXSTD), undefined)
  CXXSTD := $(shell \
    if $(CXX) -std=c++26 -E -x c++ /dev/null >/dev/null 2>&1; then echo "-std=c++26"; \
    elif $(CXX) -std=c++2c -E -x c++ /dev/null >/dev/null 2>&1; then echo "-std=c++2c"; \
    else echo "-std=c++23"; fi)
endif

CXXFLAGS ?= -O2 -Wall -Wextra -Wpedantic -Werror=return-type
ALL_CXXFLAGS := $(CXXSTD) $(CXXFLAGS) -I$(SRC_DIR) -MMD -MP
LDFLAGS  ?=

SRCS := $(wildcard $(SRC_DIR)/*.cpp)
OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

TEST_DIR := tests
TEST_BIN := $(BUILD_DIR)/gtest2pdf_tests
LIB_OBJS := $(filter-out $(OBJ_DIR)/main.o,$(OBJS))

.PHONY: all strip clean install uninstall test help

all: $(BIN)

$(BIN): $(OBJS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(ALL_CXXFLAGS) $(OBJS) -o $@ $(LDFLAGS)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(ALL_CXXFLAGS) -c $< -o $@

-include $(DEPS)

strip: $(BIN)
	$(STRIP) --strip-all $(BIN)

clean:
	rm -rf $(BUILD_DIR)

install: $(BIN)
	$(INSTALL) -d $(DESTDIR)$(BINDIR)
	$(INSTALL) -m 0755 $(BIN) $(DESTDIR)$(BINDIR)/$(TARGET)

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET)

test: $(BIN)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXSTD) $(CXXFLAGS) -I$(SRC_DIR) $(TEST_DIR)/test_suite.cpp $(LIB_OBJS) -o $(TEST_BIN) $(LDFLAGS)
	./$(TEST_BIN) $(BIN)

help:
	@echo "gtest2pdf Makefile targets (Linux Ubuntu 24.04+):"
	@echo "  make            Build $(BIN) using C++26 ($(CXXSTD))"
	@echo "  make strip      Build and strip debug/symbol tables from $(BIN)"
	@echo "  make clean      Remove the $(BUILD_DIR)/ directory and all build artifacts"
	@echo "  make install    Install $(TARGET) to $(DESTDIR)$(BINDIR)/$(TARGET)"
	@echo "  make uninstall  Remove $(DESTDIR)$(BINDIR)/$(TARGET)"
	@echo "  make test       Compile and run the unit & integration test suite"
	@echo "  make help       Show this help message"
	@echo ""
	@echo "Variables:"
	@echo "  CXX=$(CXX)"
	@echo "  CXXSTD=$(CXXSTD)"
	@echo "  PREFIX=$(PREFIX)  (default: /usr/local)"
	@echo "  BINDIR=$(BINDIR)"
	@echo "  DESTDIR=$(DESTDIR)"
