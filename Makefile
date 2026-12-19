# Lyn C++: make, make test, make check-demos, make clean; with SAN=1 everything is built with sanitizers in build/asan
CC        ?= cc
CXX       ?= c++
SDK_INC   := $(shell xcrun --show-sdk-path 2>/dev/null)/usr/include
SQLITE    := $(if $(wildcard $(SDK_INC)/sqlite3.h),-idirafter$(SDK_INC),)
WARN      := -Wall -Wextra -Wno-unused-parameter -Iinclude -Isrc $(SQLITE)
WARN      += $(shell echo 'int x;' | $(CC) -Werror -Wno-format-truncation -xc -c -o /dev/null - 2>/dev/null && echo -Wno-format-truncation)
OPT       := -O2
LDFLAGS   := -lsqlite3 -lm -lpthread -ldl

# make SAN=1 ...: the same in build/asan, with AddressSanitizer and UndefinedBehaviorSanitizer
O         := $(if $(SAN),build/asan,build)
BIN       := $(if $(SAN),build/asan,bin)
ifdef SAN
SAN_FLAGS := -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined
OPT       := -O1 $(SAN_FLAGS)
endif
CFLAGS    := $(OPT) -std=c11 $(WARN)
CXXFLAGS  := $(OPT) -std=c++20 $(WARN)

C_SRCS    := $(filter-out src/main.c,$(wildcard src/*.c))
CXX_SRCS  := $(wildcard src/*.cpp)
OBJS      := $(patsubst src/%.c,$(O)/obj/%.o,$(C_SRCS)) $(patsubst src/%.cpp,$(O)/obj/%.o,$(CXX_SRCS)) $(O)/obj/lyn_runtime_files.o
HDRS      := $(wildcard src/*.h src/*.hpp src/*.inc include/lyn/*.hpp)
RUNTIME   := $(sort $(shell find runtime/dist runtime/kit runtime/new runtime/studio runtime/admin -type f ! -name .DS_Store)) $(wildcard include/lyn/*.hpp src/*.h)

UNAME_S   := $(shell uname -s)
COMMA     := ,
FORCE_LIB := $(if $(filter Darwin,$(UNAME_S)),-Wl$(COMMA)-force_load$(COMMA)$(O)/liblyncpp.a,-Wl$(COMMA)--whole-archive $(O)/liblyncpp.a -Wl$(COMMA)--no-whole-archive)
EXPORT    := $(if $(filter Darwin,$(UNAME_S)),,-rdynamic)
LINK       = $(CXX) $(OPT) $(EXPORT) $< $(FORCE_LIB) $(LDFLAGS) -o $@

.PHONY: all clean test check-demos

all: $(BIN)/lyncpp

$(O)/obj:
	@mkdir -p $(O)/obj $(BIN)

$(O)/obj/%.o: src/%.c $(HDRS) | $(O)/obj
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/obj/%.o: src/%.cpp $(HDRS) | $(O)/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(O)/embed: tools/embed.c | $(O)/obj
	$(CC) -O2 -std=c11 -Wall -Wextra $< -o $@

$(O)/obj/lyn_runtime_files.c: $(O)/embed $(RUNTIME)
	./$(O)/embed $(RUNTIME) > $@.tmp && mv $@.tmp $@

$(O)/obj/lyn_runtime_files.o: $(O)/obj/lyn_runtime_files.c src/lyn_runtime_files.h
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/liblyncpp.a: $(OBJS)
	rm -f $@ && ar rcs $@ $(OBJS)

$(BIN)/lyncpp: $(O)/obj/main.o $(O)/liblyncpp.a
	$(LINK)

$(O)/obj/%.o: tests/%.c $(HDRS) | $(O)/obj
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/obj/%.o: tests/%.cpp $(HDRS) | $(O)/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(O)/lyn_core_test: $(O)/obj/run_core_tests.o $(O)/liblyncpp.a
	$(LINK)

$(O)/lyn_compiler_test: $(O)/obj/run_compiler_tests.o $(O)/liblyncpp.a
	$(LINK)

$(O)/lyn_broken_test: $(O)/obj/run_broken_input.o $(O)/liblyncpp.a
	$(LINK)

$(O)/lyn_api_test: $(O)/obj/run_api_tests.o $(O)/liblyncpp.a
	$(LINK)

# Runs everything, also after a failure, and fails at the end
test: all $(O)/lyn_core_test $(O)/lyn_compiler_test $(O)/lyn_broken_test $(O)/lyn_api_test
	@failed=; \
	for t in $(O)/lyn_core_test $(O)/lyn_compiler_test $(O)/lyn_api_test "$(O)/lyn_broken_test 2000"; do ./$$t || failed="$$failed $$t"; done; \
	for t in $(sort $(wildcard tests/test_*.mjs)); do LYNCPP="$(CURDIR)/$(BIN)/lyncpp" node $$t || failed="$$failed $$t"; done; \
	if [ -n "$$failed" ]; then echo "FAILED:$$failed"; exit 1; fi; echo "All tests passed"

check-demos: bin/lyncpp
	./bin/lyncpp check examples/site
	./bin/lyncpp check examples/kanban
	./bin/lyncpp check examples/roster
	./bin/lyncpp check examples/coop

clean:
	rm -rf build bin/lyncpp examples/*/.lyn-cache
