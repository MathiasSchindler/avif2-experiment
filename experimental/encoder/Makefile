CC ?= cc
READELF ?= readelf
PYTHON ?= python3
AVMDEC ?= $(abspath ../../build/reference/avm-current/avmdec)
PROJECT_DECODER ?= $(abspath ../../build/host-cmake/av2heif-decoder)
BUILD := build
TARGET := $(BUILD)/av2-encoder-experiment

CPPFLAGS := -Iinclude
COMMON_CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -fno-builtin
ENCODER_CFLAGS := $(COMMON_CFLAGS) -ffreestanding -fno-stack-protector \
	-fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-unwind-tables
NOLIBC_LDFLAGS := -nostdlib -static -no-pie -Wl,--build-id=none

CORE_SOURCES := src/memory.c src/writer.c src/range.c src/cdf.c src/obu.c \
	src/syntax_cdf.c src/syntax.c src/directional.c \
	src/m1.c src/m3.c src/m4.c src/ac8x8.c \
	src/deblock.c src/cdef.c src/restoration.c
ENCODER_SOURCES := src/main.c src/input.c src/cli_input.c src/image_input.c \
	$(CORE_SOURCES) platform/linux.c
ENCODER_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(ENCODER_SOURCES)) \
	$(BUILD)/platform/x86_64/start.o
HOT_OBJECTS := $(addprefix $(BUILD)/src/,ac8x8.o syntax.o range.o)

.PHONY: all clean test test-unit check-validators audit audit-dependencies \
	check-generated blocky-quality-gate

all: $(TARGET)

$(TARGET): $(ENCODER_OBJECTS)
	$(CC) $(NOLIBC_LDFLAGS) -o $@ $^

$(HOT_OBJECTS): ENCODER_CFLAGS := $(subst -O2,-O3,$(ENCODER_CFLAGS))

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(ENCODER_CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) -c -o $@ $<

-include $(ENCODER_OBJECTS:.o=.d)

# Hosted tests share an independent -O2 build, never the freestanding objects.
HOST := $(BUILD)/host
HOST_CORE := $(patsubst %.c,$(HOST)/%.o,$(CORE_SOURCES))
CORE_TESTS := m1-test m1-state-transaction-test m3-test m3-chroma-test \
	m4-test m4-partition-test ac8x8-test
CORE_DRIVERS := m1-multisuperblock-parity-driver m3-chroma-driver \
	m3-plane-qdelta-driver m3-plane-qdelta-production-driver \
	m3-i400-intra-driver m3-boundary-partition-driver ac8x8-color-gate-driver \
	full-directional-syntax-driver
NATIVE_TESTS := $(addprefix $(BUILD)/,bit-writer-test range-writer-test \
	$(CORE_TESTS) m1-candidate-oracle-test deblock-scaffold-test \
	platform-memory-test image-input-test input-planar-test)
DRIVERS := $(addprefix $(BUILD)/,$(CORE_DRIVERS) m2-transcript-driver \
	ac8x8-color-syntax-driver ac8x8-hardbudget-driver)

$(HOST)/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(COMMON_CFLAGS) -MMD -MP -c -o $@ $<

-include $(wildcard $(HOST)/*/*.d)

# Map build/foo-bar-test to tests/foo_bar_test.c, keeping existing driver paths.
.SECONDEXPANSION:
$(NATIVE_TESTS) $(DRIVERS) $(BUILD)/chroma-ac-syntax-driver: $(BUILD)/%: $(HOST)/tests/$$(subst -,_,$$*).o
	$(CC) -o $@ $^

$(addprefix $(BUILD)/,$(CORE_TESTS) $(CORE_DRIVERS) chroma-ac-syntax-driver): $(HOST_CORE)
$(BUILD)/bit-writer-test: $(HOST)/src/writer.o $(HOST)/src/memory.o
$(BUILD)/range-writer-test: $(HOST)/src/range.o $(HOST)/src/cdf.o
$(BUILD)/m2-transcript-driver: $(HOST)/src/range.o
$(BUILD)/deblock-scaffold-test: $(HOST)/src/deblock.o $(HOST)/src/memory.o
$(BUILD)/platform-memory-test: $(HOST)/platform/linux.o
$(BUILD)/image-input-test: $(HOST)/src/image_input.o $(HOST)/src/memory.o
$(BUILD)/input-planar-test: $(HOST)/src/input.o $(HOST)/src/memory.o $(HOST)/platform/linux.o

# These probes include the implementation under test directly.
$(BUILD)/m1-candidate-oracle-test $(BUILD)/ac8x8-hardbudget-driver: $(filter-out $(HOST)/src/ac8x8.o,$(HOST_CORE))
$(BUILD)/ac8x8-color-syntax-driver: $(addprefix $(HOST)/src/,syntax_cdf.o \
	range.o cdf.o writer.o memory.o obu.o directional.o)

audit-dependencies:
	tests/dependency_audit.sh

check-generated:
	$(PYTHON) tools/generate_cdf_subset.py --check
	$(PYTHON) tools/generate_chroma_cdf_subset.py --check
	$(PYTHON) tools/generate_dct16.py --check
	$(PYTHON) tools/generate_directional_tables.py --check
	$(PYTHON) tools/generate_input_fixtures.py --check
	$(PYTHON) tools/ac8x8_model.py --check
	$(PYTHON) tools/ac8x8_color_syntax_model.py --check
	$(PYTHON) tools/directional_fast_search.py --check

audit: audit-dependencies $(TARGET)
	READELF="$(READELF)" tests/audit_elf.sh "$(TARGET)"

check-validators:
	@test -f "$(AVMDEC)" && test -x "$(AVMDEC)" || { \
		printf '%s\n' "error: pinned avmdec is not executable: $(AVMDEC)" >&2; \
		exit 1; \
	}
	@test -f "$(PROJECT_DECODER)" && test -x "$(PROJECT_DECODER)" || { \
		printf '%s\n' "error: project decoder is not executable: $(PROJECT_DECODER)" >&2; \
		exit 1; \
	}

# Keep standalone design investigations outside the regular regression suite.
STANDALONE := tests/test_ac8x8_chroma_context_model.py \
	tests/test_ac8x8_color_search_design.py tests/test_encoder_32x32_investigation.py
PY_TESTS := $(filter-out $(STANDALONE),$(wildcard tests/test_*.py))

test: check-validators
test-unit: TEST_ENV := ENCODER_TEST_UNIT_ONLY=1
test test-unit: check-generated audit $(NATIVE_TESTS) $(DRIVERS)
	@set -e; for program in $(NATIVE_TESTS); do "$$program"; done
	tests/smoke.sh "$(TARGET)" "$(BUILD)"
	tests/input_errors.sh "$(TARGET)" "$(BUILD)"
	tests/cli_contract.sh "$(TARGET)" "$(BUILD)"
	tests/atomic_output.sh "$(TARGET)" "$(BUILD)"
	$(TEST_ENV) AVMDEC="$(AVMDEC)" PROJECT_DECODER="$(PROJECT_DECODER)" \
		$(PYTHON) -m unittest $(PY_TESTS)

blocky-quality-gate: all check-validators $(BUILD)/ac8x8-color-gate-driver
	$(PYTHON) tools/blocky_quality_gate.py --avmdec "$(AVMDEC)" \
		--project-decoder "$(PROJECT_DECODER)"

clean:
	rm -rf "$(BUILD)"
