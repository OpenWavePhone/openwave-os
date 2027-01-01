# Builds openwave-tool and its tests for this computer. scripts/openwave-tool starts make when it is needed.
ROOT := $(abspath ../..)
OUT ?= $(ROOT)/out/openwave-tool-$(shell uname -m)
CXX := $(or $(OPENWAVE_HOST_CXX),/usr/bin/c++)
DISPLAY := $(ROOT)/build/frontend
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -MMD -MP -DTOOL_ROOT='"$(ROOT)"'
LDLIBS := -ldl
OBJECTS := $(patsubst %.cpp,$(OUT)/%.o,$(wildcard *.cpp)) $(OUT)/bundle-manifest.o \
	$(patsubst $(DISPLAY)/%.cpp,$(OUT)/display/%.o,$(wildcard $(DISPLAY)/*.cpp))
TESTS := $(patsubst %.cpp,$(OUT)/%.o,$(wildcard tests/*.cpp)) $(patsubst $(DISPLAY)/%.cpp,$(OUT)/display/%.o,$(wildcard $(DISPLAY)/tests/*.cpp))

# env.sh sets these for the phone's programs.
unexport CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH CFLAGS CPPFLAGS LDFLAGS

$(OUT)/openwave-tool: $(OBJECTS)
$(OUT)/openwave-tool-tests: $(TESTS) $(filter-out $(OUT)/main.o,$(OBJECTS))
$(OUT)/openwave-tool $(OUT)/openwave-tool-tests:
	$(CXX) -o $@.new $^ $(LDLIBS)
	mv $@.new $@

$(OUT)/%.o: %.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# What ./build-openwave shows
$(OUT)/display/%.o: $(DISPLAY)/%.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -I. -c -o $@ $<

# The SDK has this file too. There it is compiled by itself.
$(OUT)/bundle-manifest.o: $(ROOT)/cmake/bundle-manifest.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -DOPENWAVE_TOOL -c -o $@ $<

check: $(OUT)/openwave-tool $(OUT)/openwave-tool-tests

clean:
	rm -rf $(OUT)

.PHONY: check clean
-include $(OBJECTS:.o=.d) $(TESTS:.o=.d)
