# The same consumer for Make (OO-Amp's way): ooe-test-api.pc says the flags and the libraries.
#
#   make PKG_CONFIG_PATH=<ooe-6502's build tree>/pkgconfig OUT=<dir>

PKG_CONFIG ?= pkg-config
OUT ?= .
CXX ?= c++

export PKG_CONFIG_PATH
CXXFLAGS := $(shell $(PKG_CONFIG) --cflags ooe-test-api)
LDLIBS := $(shell $(PKG_CONFIG) --libs ooe-test-api)

$(OUT)/boot_kit: boot_kit.cpp
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDLIBS)
