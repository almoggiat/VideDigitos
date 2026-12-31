#ifndef FINGER_DETECTOR_HPP
#define FINGER_DETECTOR_HPP

#include <opencv2/core.hpp> //core import for opencv
#include <vector> //work with vecors(for the images)

// ======================= TUNABLE PARAMETERS =======================

// Input is CV_8UC3. OpenCV BGR = 2; RGB = 0.
#define FD_RED_CHANNEL_INDEX                0

// ESC: all three color values at a pixel must be <= this value.
// At least this fraction of the image must satisfy that condition.
#define FD_ESC_BLACK_THRESHOLD              15
#define FD_ESC_BLACK_FRACTION               0.95

// Red-channel preprocessing and Canny.
#define FD_GAUSSIAN_KERNEL_SIZE             5
#define FD_GAUSSIAN_SIGMA                   1.0
#define FD_CANNY_LOW_THRESHOLD              30.0
#define FD_CANNY_HIGH_THRESHOLD             90.0
#define FD_CANNY_SOBEL_SIZE                 3
#define FD_CANNY_L2_GRADIENT                true

// Before Canny, the red channel is split into hand (white) and background
// (black). The split value is chosen per image (Otsu's method).
// The hand must be brighter than the background by at least this much on
// average. Otherwise there is no hand, only shadows or noise.
#define FD_MIN_HAND_CONTRAST                60.0
#define FD_OTSU_SCALE                       0.5

// Add darkness beyond the camera edges so a contour touching the frame
// can be followed around the visible border and back into the image.
//purpose is for the travesal over the edge to continue if you reach the border
#define FD_BORDER_PADDING_PX                8
#define FD_BORDER_RED_VALUE                 0

// Close small gaps between Canny edge pixels. Set radius to 0 to disable.
#define FD_EDGE_CLOSE_RADIUS_PX             1
#define FD_EDGE_CLOSE_ITERATIONS            1

// Reject tiny contours and contours enclosing almost the entire frame.
//area is the countour after the filling proccess
#define FD_MIN_CONTOUR_AREA_FRACTION        0.01
#define FD_MAX_CONTOUR_AREA_FRACTION        0.90
#define FD_MIN_CONTOUR_POINTS               40

// Calibration only: a smaller contour is a fragment, not a fist.
#define FD_MIN_FIST_AREA_FRACTION           0.05


// Calibration scale factor for the hand
//consider adding a fixed pixels addition

#define FD_PALM_CONTOUR_SCALE          1.10

// Retain the calibrated fist and forearm silhouette as well as the
// circular palm area. Dilation tolerates slight motion/palm expansion.
#define FD_CALIBRATION_MASK_MARGIN_PX       25

// A contiguous excursion outside the palm area is one finger if both
// its contour point count and maximum depth meet these thresholds.
#define FD_MIN_FINGER_CONTOUR_POINTS        24
#define FD_MIN_FINGER_DEPTH_PX              12.0

// Noise/uncertainty guards.
#define FD_MIN_PALM_CONTACT_FRACTION        0.08
#define FD_MAX_ZERO_OUTSIDE_POINTS          20

// Outputs. Invalid is not a digit and must not enter the password.
#define FD_INVALID                          (-1)
#define FD_ESC                              27
#define FD_MAX_FINGERS                      5

// ============================ DETECTOR ============================
// One instance per camera/CV thread. No GUI, camera, or password logic.
// The input image is never modified.
class FingerDetector {
public:
    // Show a closed fist in the normal operating position first.
    // Failed calibration leaves the detector uncalibrated.
    bool calibrate(const cv::Mat& image);

    // Returns 0..5, FD_ESC, or FD_INVALID if no reliable digit exists.
    // ESC can be recognized before calibration.
    int detect(const cv::Mat& image) const;

    void reset();
    bool isCalibrated() const { return calibrated_; }

    // Debug helpers: coords are relative to the ORIGINAL image.
    cv::Point2f palmCenter() const;
    double palmRadius() const { return radius_; }
    cv::Mat palmMask() const; // CV_8UC1 copy; white means inside palm area.

#ifdef CV_TEST_MODE
    // The hand border that detect() follows. Empty if none was found.
    static std::vector<cv::Point> handBorder(const cv::Mat& image);
#endif

private:
    using Contour = std::vector<cv::Point>;

    static bool isValidImage(const cv::Mat& image);
    static bool isEscape(const cv::Mat& image);
    static bool separateHand(cv::Mat& red);
    static void customClosing(cv::Mat& edges);
    static Contour findHandContour(const cv::Mat& image);
    static double quantile(std::vector<double> values, double fraction);
    static cv::Point2f meanPoint(const Contour& points);

    bool calibrated_ = false;
    cv::Size imageSize_;
    cv::Point2f center_; // padded-image coordinates
    double radius_ = 0.0;
    cv::Mat palmMask_;  // padded-image coordinates
    cv::Mat outsideDistance_; // distance to accepted palm area, in px
};

#endif
