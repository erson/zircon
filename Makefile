CC = gcc
CFLAGS = -Wall -Wextra -pedantic -I./include
DEBUG ?= 0
# Distributions can already define _FORTIFY_SOURCE. It needs optimization.
FORTIFY = -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=2
HARDEN_CFLAGS ?= -fstack-protector-strong -fPIE
CFLAGS += $(HARDEN_CFLAGS)

ifeq ($(DEBUG), 1)
    CFLAGS += -g -O0 -DDEBUG
else
    CFLAGS += -O2 -DNDEBUG $(FORTIFY)
endif

LDFLAGS = -lpthread

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    PLATFORM = macos
endif
ifeq ($(UNAME_S),Linux)
    PLATFORM = linux
    CFLAGS += -D_GNU_SOURCE
    LDFLAGS += -pie -Wl,-z,relro,-z,now
endif
ifeq ($(UNAME_S),FreeBSD)
    PLATFORM = freebsd
endif

SRC_DIR = src
PLATFORM_DIR = src/platform
TEST_DIR = test
OBJ_DIR = obj
BIN_DIR = bin

SRCS = $(wildcard $(SRC_DIR)/*.c)
PLATFORM_SRCS = $(wildcard $(PLATFORM_DIR)/*.c)
OBJS = $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
PLATFORM_OBJS = $(PLATFORM_SRCS:$(PLATFORM_DIR)/%.c=$(OBJ_DIR)/platform_%.o)

TARGET = $(BIN_DIR)/zircon


all: setup $(TARGET) bin/zircon-tools/libzircon.a stage-tools

# Source trees synced from another machine can have older mtimes than bin.
.PHONY: stage-tools
stage-tools: | setup
	@mkdir -p bin/zircon-tools
	@set -e; for src in tools/site.py tools/optimize.py tools/preview.py tools/integrations.py tools/sessions.py skills/zircon/SKILL.md tools/history.py tools/benchmark.py tools/mcp_server.py tools/packed.c; do \
	    dst=bin/zircon-tools/$${src##*/}; cmp -s "$$src" "$$dst" || cp "$$src" "$$dst"; \
	done

obj/packed_main.o: src/main.c | setup
	$(CC) $(CFLAGS) -Dmain=zircon_main -MMD -MP -c $< -o $@

-include obj/packed_main.d
bin/zircon-tools/libzircon.a: obj/packed_main.o $(filter-out obj/main.o,$(OBJS)) $(PLATFORM_OBJS)
	@mkdir -p bin/zircon-tools
	@rm -f $@
	@ar rcs $@ $(filter %.o,$^)

# Original test target for backward compatibility
test-original: test-unit

setup:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) www

$(TARGET): $(OBJS) $(PLATFORM_OBJS)
	@echo "Linking $(TARGET)..."
	@$(CC) $(OBJS) $(PLATFORM_OBJS) -o $@ $(LDFLAGS)
	@echo "Build complete: $@ ($(PLATFORM))"

$(OBJS) $(PLATFORM_OBJS): | setup
-include $(OBJS:.o=.d) $(PLATFORM_OBJS:.o=.d)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@echo "Compiling $<..."
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/platform_%.o: $(PLATFORM_DIR)/%.c
	@echo "Compiling platform/$*.c..."
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.o: $(TEST_DIR)/%.c
	@echo "Compiling $<..."
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

clean:
	@echo "Cleaning build files..."
	@rm -rf $(OBJ_DIR)/* $(BIN_DIR)/*

install: all
	@echo "Installing to /usr/local/bin (requires sudo)..."
	@sudo cp $(TARGET) /usr/local/bin/
	@sudo cp -R bin/zircon-tools /usr/local/bin/
	@sudo mkdir -p /usr/local/share/zircon
	@sudo cp -r www/* /usr/local/share/zircon/
	@echo "Installation complete"

uninstall:
	@echo "Uninstalling (requires sudo)..."
	@sudo rm -f /usr/local/bin/zircon
	@sudo rm -rf /usr/local/bin/zircon-tools
	@sudo rm -rf /usr/local/share/zircon
	@echo "Uninstallation complete"

distclean: clean
	@echo "Removing all generated files and directories..."
	@rm -rf $(OBJ_DIR) $(BIN_DIR)

platform-info: setup $(PLATFORM_OBJS)
	@echo "Platform: $(PLATFORM)"
	@echo "Compiler: $(CC)"
	@echo "CFLAGS: $(CFLAGS)"

help:
	@echo "Available targets:"
	@echo "  all            - Build the server (default)"
	@echo "  platform-info  - Show platform detection info"
	@echo "  test           - Run unit and live HTTP tests"
	@echo "  test-original  - Alias for test-unit"
	@echo "  test-unit      - Run unit tests only"
	@echo "  test-security  - Run live HTTP checks including security headers"
	@echo "  test-performance - Run performance tests only"
	@echo "  test-integration - Run integration tests only"
	@echo "  test-mcp       - Test stdio tools with the optional Python MCP SDK"
	@echo "  test-memory    - Run memory tests with valgrind"
	@echo "  test-stress    - Run stress tests"
	@echo "  test-build     - Build test binaries only"
	@echo "  test-clean     - Clean test artifacts"
	@echo "  test-help      - Show detailed test help"
	@echo "  clean          - Remove object files and binaries"
	@echo "  distclean      - Remove all generated files and directories"
	@echo "  install        - Install to /usr/local/bin (requires sudo)"
	@echo "  uninstall      - Remove from /usr/local/bin (requires sudo)"
	@echo "  help           - Show this help message"
	@echo ""
	@echo "Options:"
	@echo "  DEBUG=1        - Build with debug symbols and without optimization"

# Test targets
.PHONY: test test-unit test-security test-performance test-integration test-memory test-stress test-clean test-build test-help

# Run all tests (comprehensive test suite)
test: test-unit
	$(MAKE) test-integration

.PHONY: test-mcp
test-mcp: all
	python3 test/mcp_client.py

.PHONY: test-all
test-all:
	./test/run_all_tests.sh

# Run unit tests only
test-unit:
	@echo "Running unit tests..."
	@./test/run_all_tests.sh unit

# Run live HTTP checks including security headers
test-security:
	@echo "Running security tests..."
	@./test/run_all_tests.sh security

# Run performance tests only
test-performance:
	@echo "Running performance tests..."
	@./test/run_all_tests.sh performance

# Run integration tests only
test-integration: all
	python3 test/agent.py
	python3 test/workflows.py
	python3 test/test_site.py
	python3 test/optimize.py
	python3 test/features.py
	python3 test/reload.py
	python3 test/history.py
	python3 test/http_live.py
	ZIRCON_TEST_WORKERS=1 python3 test/http_live.py

# Run memory tests with valgrind
test-memory:
	@echo "Running memory tests..."
	@./test/run_all_tests.sh memory

# Run stress tests
test-stress: all
	@echo "Running stress tests..."
	@./test/stress_test.sh

# Build test binaries only
test-build:
	@echo "Building test binaries..."
	@./test/run_all_tests.sh build

# Clean test artifacts
test-clean:
	@echo "Cleaning test artifacts..."
	@./test/run_all_tests.sh clean

# Help target for tests
test-help:
	@echo "Available test targets:"
	@echo "  test           - Run unit, CLI and live HTTP tests"
	@echo "  test-unit      - Run unit tests only"
	@echo "  test-security  - Run live HTTP checks including security headers"
	@echo "  test-performance - Run performance tests only"
	@echo "  test-integration - Run integration tests only"
	@echo "  test-memory    - Run memory tests with valgrind"
	@echo "  test-stress    - Run stress tests"
	@echo "  test-build     - Build test binaries only"
	@echo "  test-clean     - Clean test artifacts"
	@echo "  test-help      - Show this help message"
	@echo ""
	@echo "Test categories:"
	@echo "  Unit Tests     - Fast, isolated tests for individual functions"
	@echo "  Security Tests - Comprehensive vulnerability and attack vector testing"
	@echo "  Performance    - Load testing and performance benchmarks"
	@echo "  Integration    - End-to-end functionality testing"
	@echo "  Memory Tests   - Memory leak detection with valgrind"
	@echo "  Stress Tests   - High-load and resource exhaustion testing"

.PHONY: all clean setup test-original install uninstall distclean help


.PHONY: strict sanitize fuzz
strict:
	$(MAKE) clean
	$(MAKE) CFLAGS="$(CFLAGS) -Werror" all

sanitize: setup
	$(CC) $(filter-out -D_FORTIFY_SOURCE=2,$(CFLAGS)) -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all $(SRCS) $(PLATFORM_SRCS) $(LDFLAGS) -o bin/zircon-san
	ZIRCON_BIN=bin/zircon-san python3 test/http_live.py

FUZZ_CC ?= clang
fuzz: setup
	$(FUZZ_CC) -Iinclude -g -O1 -fsanitize=fuzzer,address,undefined fuzz/http.c src/http.c -o bin/fuzz-http
	./bin/fuzz-http -runs=10000 -max_len=8192

.PHONY: uring
uring: setup
	$(CC) $(CFLAGS) -DZIRCON_URING $(SRCS) $(PLATFORM_SRCS) $(LDFLAGS) -luring -o bin/zircon-uring
	ZIRCON_BIN=bin/zircon-uring python3 test/http_live.py

TLS_CFLAGS ?= $(shell pkg-config --cflags openssl libnghttp2)
TLS_LIBS ?= $(shell pkg-config --libs openssl libnghttp2)
.PHONY: tls
tls: setup
	$(CC) $(CFLAGS) -Werror -DZIRCON_TLS $(TLS_CFLAGS) $(SRCS) $(PLATFORM_SRCS) $(LDFLAGS) $(TLS_LIBS) -o bin/zircon-tls

.PHONY: completions
completions: all
	python3 tools/completions.py
