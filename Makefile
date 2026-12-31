# Builds the embproj program.
#
# Buildroot calls this file from package/embproj/embproj.mk and passes its own
# compiler and flags (CXX, CXXFLAGS, LDFLAGS, PKG_CONFIG) on the command line.
#
# Targets:
#     make                          build build/embproj
#     make install DESTDIR=<dir>    copy it to <dir>/usr/bin/embproj
#     make test                     build and run the finger detector test here
#     make clean
#
# Add CV_TEST_MODE=1 to build the CV test mode, which saves images of what the
# finger detector sees (see readme.md).

CXX ?= g++
CXXFLAGS ?= -O2
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr
BUILD_DIR ?= build
CV_TEST_MODE ?= 0

# The test mode has its own build directory, so switching it on or off never
# mixes object files of the two versions.
ifeq ($(CV_TEST_MODE),1)
BUILD_DIR := $(BUILD_DIR)/cv_test
CV_TEST_FLAGS = -DCV_TEST_MODE
endif

# Every .cpp file in src/ and its subdirectories.
SRCS := $(wildcard src/*.cpp src/*/*.cpp)
OBJS := $(SRCS:%.cpp=$(BUILD_DIR)/%.o)
TEST_OBJS := $(BUILD_DIR)/test/finger_detector_test.o \
	$(BUILD_DIR)/src/finger_detector.o

# pkg-config supplies the header directories and libraries. For OpenCV only
# the header directory is used, because its list names every OpenCV module.
OPENCV_CFLAGS = $(shell $(PKG_CONFIG) --cflags opencv4)
OPENCV_LIBS = -lopencv_imgproc -lopencv_core
DRIVER_CFLAGS = $(shell $(PKG_CONFIG) --cflags libcamera libgpiod)
DRIVER_LIBS = $(shell $(PKG_CONFIG) --libs libcamera libgpiod)

ALL_CXXFLAGS = -std=c++17 -Wall -Wextra -pthread -MMD -MP -Iinc $(CV_TEST_FLAGS) $(CXXFLAGS)

.PHONY: all install test clean

all: $(BUILD_DIR)/embproj

$(BUILD_DIR)/embproj: $(OBJS)
	$(CXX) $(LDFLAGS) -pthread $^ $(OPENCV_LIBS) $(DRIVER_LIBS) -lrt -o $@

$(BUILD_DIR)/finger_detector_test: $(TEST_OBJS)
	$(CXX) $(LDFLAGS) -pthread $^ $(OPENCV_LIBS) -o $@

# Only the drivers in src/hardware need the libcamera and libgpiod headers.
$(BUILD_DIR)/src/hardware/%.o: ALL_CXXFLAGS += $(DRIVER_CFLAGS)

$(BUILD_DIR)/%.o: %.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(ALL_CXXFLAGS) $(OPENCV_CFLAGS) -c $< -o $@

install: all
	install -D -m 0755 $(BUILD_DIR)/embproj $(DESTDIR)$(PREFIX)/bin/embproj

test: $(BUILD_DIR)/finger_detector_test
	./$<

clean:
	rm -rf $(BUILD_DIR)

-include $(OBJS:.o=.d) $(TEST_OBJS:.o=.d)
