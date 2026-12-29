# test

`finger_detector_test.cpp` checks the finger detector with drawn images: 0 to 5
fingers, calibration, the dark image that means ESC, and invalid images. It
needs no camera and does not test real photos.

Run it on a PC from the top folder:

    make test

This needs a C++ compiler, pkg-config and OpenCV 4 (`libopencv-dev` on Ubuntu).
It prints PASS or FAIL for each check. The test is not part of the Buildroot
package.
