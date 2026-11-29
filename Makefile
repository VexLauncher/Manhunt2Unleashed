# Manhunt 2: Reborn - build script
#
# Targets
#   make            build the recompiler tool and the runtime static library
#   make test       build and run the verification suite
#   make windows    cross-compile the Windows x64 executable (needs mingw-w64)
#
# The runtime is portable C++17. The Win32 host layer in src/main_win32.cpp
# is compiled only for Windows targets.

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-variable
INCLUDES  = -Iruntime -Isrc
LDFLAGS   ?=
LIBS      = -lm

BUILD = build
OBJ   = $(BUILD)/obj

RUNTIME_SRC = \
	runtime/log.cpp \
	runtime/elf_loader.cpp \
	runtime/ee_memory.cpp \
	runtime/ee_devices.cpp \
	runtime/ee_interp.cpp \
	runtime/ee_run.cpp \
	runtime/gs.cpp \
	runtime/spu2.cpp \
	runtime/vu.cpp

RUNTIME_OBJ = $(patsubst runtime/%.cpp,$(OBJ)/%.o,$(RUNTIME_SRC))

TOOL_OBJ = $(OBJ)/recompile.o

.PHONY: all test clean windows

all: $(BUILD)/m2r-recompile $(BUILD)/libm2r.a

$(BUILD):
	@mkdir -p $(BUILD)

$(OBJ):
	@mkdir -p $(OBJ)

$(OBJ)/%.o: runtime/%.cpp | $(OBJ)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(OBJ)/recompile.o: tools/recompiler/recompile.cpp | $(OBJ)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

# The portable config/keybind layer lives in src/ but is part of the library so
# the tests and the Windows host share exactly the same parser.
$(OBJ)/config.o: src/config.cpp | $(OBJ)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/libm2r.a: $(RUNTIME_OBJ) $(OBJ)/config.o
	@mkdir -p $(BUILD)
	ar rcs $@ $^

$(BUILD)/m2r-recompile: $(TOOL_OBJ) $(BUILD)/libm2r.a
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS) $(LIBS)

# ------------------------------------------------------------------ tests

$(BUILD)/test_runtime: tests/test_runtime.cpp $(BUILD)/libm2r.a | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/test_runtime.cpp $(BUILD)/libm2r.a -o $@ $(LDFLAGS) $(LIBS)

$(BUILD)/test/synth.elf: tests/make_test_elf.py | $(BUILD)
	@mkdir -p $(BUILD)/test
	python3 tests/make_test_elf.py $@

$(BUILD)/test/synth_gen.cpp: $(BUILD)/test/synth.elf $(BUILD)/m2r-recompile
	$(BUILD)/m2r-recompile $(BUILD)/test/synth.elf $@

$(BUILD)/diff_test: tests/diff_harness.cpp $(BUILD)/test/synth_gen.cpp $(BUILD)/libm2r.a | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/diff_harness.cpp $(BUILD)/test/synth_gen.cpp $(BUILD)/libm2r.a -o $@ $(LDFLAGS) $(LIBS)

test: $(BUILD)/test_runtime $(BUILD)/diff_test
	@mkdir -p $(BUILD)/test
	@echo "=== runtime subsystem tests ==="
	@$(BUILD)/test_runtime
	@echo "=== recompiler differential test ==="
	@$(BUILD)/diff_test $(BUILD)/test/synth.elf

# ---------------------------------------------------------------- windows

# Requires x86_64-w64-mingw32-g++ and the static runtimes:
#   sudo apt install g++-mingw-w64-x86-64
windows:
	@mkdir -p $(BUILD)/win
	x86_64-w64-mingw32-g++ -std=c++17 -O2 -DWIN32_LEAN_AND_MEAN \
		-Iruntime -Isrc $(RUNTIME_SRC) src/config.cpp src/main_win32.cpp \
		-static -static-libgcc -static-libstdc++ \
		-lgdi32 -lwinmm -lole32 -luser32 -lshell32 \
		-o $(BUILD)/win/Manhunt2Reborn.exe
	@echo "built $(BUILD)/win/Manhunt2Reborn.exe"

clean:
	rm -rf $(BUILD)
