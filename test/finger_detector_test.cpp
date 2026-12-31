#include "finger_detector.hpp"

#include <opencv2/imgproc.hpp>
#include <iostream>
#include <string>

// Synthetic test image configuration.
static constexpr int WIDTH = 320;
static constexpr int HEIGHT = 300;

static cv::Scalar handColor()
{
    cv::Scalar color(0, 0, 0);
    color[FD_RED_CHANNEL_INDEX] = 210;
    return color;
}

static cv::Mat makeHand(int fingers, bool touching = false, bool clipped = false)
{
    cv::Mat image = cv::Mat::zeros(HEIGHT, WIDTH, CV_8UC3);
    const cv::Scalar color = handColor();
    cv::rectangle(image, cv::Point(90, 145), cv::Point(230, 240),
                  color, cv::FILLED);
    cv::rectangle(image, cv::Point(143, 230), cv::Point(177, HEIGHT - 1),
                  color, cv::FILLED); // Forearm intersects the frame border.

    if (touching) {
        cv::rectangle(image, cv::Point(95, 30), cv::Point(136, 155),
                      color, cv::FILLED);
    } else {
        for (int i = 0; i < fingers; ++i) {
            const int x = 95 + 27 * i;
            cv::rectangle(image, cv::Point(x, clipped ? 0 : 30),
                          cv::Point(x + 15, 155), color, cv::FILLED);
        }
    }
    return image;
}

// The same hand as the camera sees it: gray background, blurry hand edge.
static cv::Mat makeCameraHand(int fingers)
{
    cv::Mat image;
    cv::max(makeHand(fingers), cv::Scalar::all(46), image);
    cv::GaussianBlur(image, image, cv::Size(), 6.0);
    return image;
}

static int failures = 0;

static void check(const std::string& name, int actual, int expected)
{
    const bool passed = actual == expected;

    std::cout << (passed ? "PASS " : "FAIL ") << name;

    if (!passed) {
        std::cout << ": got " << actual << ", expected " << expected;
        ++failures;
    }

    std::cout << '\n';
}

// Nearly black image in which the given fraction of the rows is bright.
static cv::Mat makeDark(double brightFraction)
{
    cv::Mat image(HEIGHT, WIDTH, CV_8UC3,
                  cv::Scalar::all(FD_ESC_BLACK_THRESHOLD));
    image.rowRange(0, cvRound(HEIGHT * brightFraction))
         .setTo(cv::Scalar::all(FD_ESC_BLACK_THRESHOLD + 1));
    return image;
}

int main()
{
    FingerDetector detector;

    // Before calibration only ESC is recognized.
    check("uncalibrated hand is invalid", detector.detect(makeHand(2)), FD_INVALID);
    check("uncalibrated dark image is ESC", detector.detect(makeDark(0.0)), FD_ESC);
    check("dark image does not calibrate", detector.calibrate(makeDark(0.0)), false);
    check("empty image does not calibrate", detector.calibrate(cv::Mat()), false);

    check("fist calibrates", detector.calibrate(makeHand(0)), true);

    for (int fingers = 0; fingers <= FD_MAX_FINGERS; ++fingers) {
        check(std::to_string(fingers) + " fingers",
              detector.detect(makeHand(fingers)), fingers);
        check(std::to_string(fingers) + " fingers, cut off by the image edge",
              detector.detect(makeHand(fingers, false, true)), fingers);
    }

    check("touching fingers count as one", detector.detect(makeHand(2, true)), 1);

    cv::Mat shifted;
    const cv::Mat shift = (cv::Mat_<double>(2, 3) << 1, 0, 3, 0, 1, 0);
    cv::warpAffine(makeHand(0), shifted, shift, cv::Size(WIDTH, HEIGHT));
    check("fist moved by 3 pixels", detector.detect(shifted), 0);

    // ESC needs FD_ESC_BLACK_FRACTION of the image to be dark.
    check("4% bright is ESC", detector.detect(makeDark(0.04)), FD_ESC);
    check("6% bright is not ESC", detector.detect(makeDark(0.06)), FD_INVALID);

    check("empty image is invalid", detector.detect(cv::Mat()), FD_INVALID);
    check("other image size is invalid",
          detector.detect(cv::Mat(HEIGHT / 2, WIDTH, CV_8UC3, handColor())),
          FD_INVALID);

    check("blurry fist on gray calibrates",
          detector.calibrate(makeCameraHand(0)), true);

    for (int fingers = 0; fingers <= 3; ++fingers) {
        check(std::to_string(fingers) + " fingers, blurry on gray",
              detector.detect(makeCameraHand(fingers)), fingers);
    }

    // Images that must not be accepted as a fist.
    cv::Mat shadow(HEIGHT, WIDTH, CV_8UC3, cv::Scalar::all(46));
    shadow.colRange(0, WIDTH / 2).setTo(cv::Scalar::all(21));
    check("shadow does not calibrate", detector.calibrate(shadow), false);

    cv::Mat fragment(HEIGHT, WIDTH, CV_8UC3, cv::Scalar::all(46));
    cv::rectangle(fragment, cv::Point(270, 250), cv::Point(WIDTH, HEIGHT),
                  handColor(), cv::FILLED);
    check("small fragment does not calibrate",
          detector.calibrate(fragment), false);

    detector.reset();
    check("reset removes the calibration", detector.isCalibrated(), false);

    std::cout << (failures == 0 ? "All tests passed\n" : "Some tests failed\n");

    return failures == 0 ? 0 : 1;
}
