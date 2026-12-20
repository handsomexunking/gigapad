SHELL := sh.exe
CXX := g++
WINDRES := windres
CPPFLAGS := -Isrc -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN
CXXFLAGS := -std=c++20 -march=x86-64 -msse2 -Os -ffunction-sections -fdata-sections -Wall -Wextra -Wpedantic -MMD -MP
LDFLAGS := -Wl,--gc-sections -s -static -static-libgcc -static-libstdc++
LDLIBS := -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic -lpsapi
CORE := $(patsubst src/core/%.cpp,build/%.o,$(wildcard src/core/*.cpp))
LIB := build/libgigapad.a
TEST := build/test_piece_table.exe
BENCH := build/bench_large_file.exe
GUI := $(patsubst src/gui/%.cpp,build/gui_%.o,$(wildcard src/gui/*.cpp))
APP := build/gigapad.exe
GUI_LIBS := -ld2d1 -ldwrite -lcomdlg32 -lshell32 -limm32 -lole32 -ladvapi32 -lgdi32 -luser32

.PHONY: all core test bench stage1 stage2 stage3 stress stage5 stage5_5 release clean
all: core $(TEST) $(BENCH) $(APP)
core: $(LIB)
release: $(APP)
	objdump -p $< | awk -v bytes="$$(wc -c < $<)" -f scripts/check_release.awk
test: $(TEST)
	./$(TEST)
bench: $(BENCH)
	./$(BENCH) "$(FILE)"
stage1: $(TEST) $(BENCH)
	python scripts/accept_stage1.py
stage2: test release build/test_editor.exe
	./build/test_editor.exe
	python tests/gui_smoke.py --mib 2048
stage3: release build/test_stage3.exe
	./build/test_stage3.exe
	python scripts/bench_search.py
	python tests/gui_stage3.py
stress: build/test_save_stress.exe $(APP)
	./build/test_save_stress.exe
	python tests/spill_cleanup.py
	python tests/gui_focus.py
stage5: release build/test_stage5.exe
	python tests/stage5.py
	python scripts/audit_release.py
build/test_stage5.exe: build/test_stage5.o build/gui_editor.o build/gui_settings.o $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ -ladvapi32 -lgdi32 -luser32 $(LDLIBS) -o $@
build:
	mkdir -p build
build/%.o: src/core/%.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
build/gui_%.o: src/gui/%.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
build/%.o: tests/%.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(LIB): $(CORE)
	ar rcs $@ $^
build/gigapad_res.o: resources/gigapad.rc resources/resource.h assets/gigapad.ico resources/gigapad.manifest Makefile | build
	$(WINDRES) -I . -I resources -i $< -O coff -o $@
$(APP): $(GUI) build/gigapad_res.o $(LIB)
	$(CXX) $(LDFLAGS) -municode -mwindows $^ $(LDLIBS) $(GUI_LIBS) -o $@
build/test_editor.exe: build/test_editor.o build/gui_editor.o $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ $(LDLIBS) -o $@
build/stress_index.o: src/core/line_index.cpp Makefile | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DGP_STRESS_INDEX -c $< -o $@
build/test_save_stress.exe: build/test_save_stress.o build/stress_index.o $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ $(LDLIBS) -o $@
stage5_5: release build/test_stage55.exe build/window55.exe
	python tests/stage55.py
	python scripts/audit_release.py
build/test_stage55.exe: build/test_stage55.o build/gui_editor.o $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ $(LDLIBS) -o $@
build/window55.exe: build/window55.o $(GUI) $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ $(LDLIBS) $(GUI_LIBS) -o $@
$(TEST) $(BENCH) build/test_stage3.exe: build/%.exe: build/%.o $(LIB)
	$(CXX) $(LDFLAGS) -municode $^ $(LDLIBS) -o $@
clean:
	rm -rf build
-include $(wildcard build/*.d)
