# Host tests of the Memory Debugger (no PS5 SDK): every <part>/tests/test_*.cpp
# becomes one program, linked with every host source of every part.
# Sources that need the console are named *_ps5.cpp and stay out.
#   make test            all parts
#   make test PART=core  one part
ROOT := $(abspath .)
REPO := $(abspath ../..)
BUILD := $(ROOT)/build/host
HOST_CXX ?= c++
CXXFLAGS := -std=c++20 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined \
	-DMEMDBG_HOST_TEST=1 -I$(ROOT)/include -I$(ROOT) -I$(REPO)/third_party
PART ?= *
SOURCES := $(filter-out %_ps5.cpp,$(wildcard $(ROOT)/*/*.cpp))
TESTS := $(wildcard $(ROOT)/$(PART)/tests/test_*.cpp)
BINS := $(patsubst $(ROOT)/%.cpp,$(BUILD)/%,$(TESTS))

.PHONY: test clean
test: $(BINS)
	@fail=0; for t in $(BINS); do $$t || fail=1; done; exit $$fail

$(BUILD)/%: $(ROOT)/%.cpp $(SOURCES) $(wildcard $(ROOT)/include/memdbg/*.hpp) $(wildcard $(ROOT)/*/*.hpp)
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(CXXFLAGS) $< $(SOURCES) -lpthread -o $@

clean:
	rm -rf $(ROOT)/build
