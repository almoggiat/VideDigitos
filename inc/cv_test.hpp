#pragma once

// CV test mode: saves images that show what the finger detector sees.
// Exists only in a build with CV_TEST_MODE=1 (see the Makefile).
#ifdef CV_TEST_MODE

#include "finger_detector.hpp"

// Call with the image that completed the calibration, and the image of the
// empty scene. Starts a new set.
void cv_test_start(const FingerDetector& detector, const cv::Mat& image,
                   const cv::Mat& empty_image);

// Call with every later image. Saves one every CV_TEST_INTERVAL_MS, and
// packs the set into /tmp/cv_test_<seconds since boot>.tar.gz after the
// last one.
void cv_test_update(const FingerDetector& detector, const cv::Mat& image);

#endif
