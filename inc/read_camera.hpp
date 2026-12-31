#pragma once

#include <opencv2/core.hpp>

// Called by the camera thread when it starts and before it ends, so a
// restart by the watchdog also reopens the camera.
bool camera_init();
void camera_release();

// Read the next image as CV_8UC3 in B, G, R order. Returns false on failure,
// or when no usable image arrives within CAMERA_FRAME_TIMEOUT_MS.
bool read_camera(cv::Mat& image);

// true: keep the exposure and colors of the last image from now on, also after
// the camera is reopened. The next images may still be a little different.
// false: let the camera choose them automatically again.
void camera_fix_exposure(bool fixed);
