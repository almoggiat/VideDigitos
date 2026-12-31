#include "finger_detector.hpp"

#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>


//remove once I cofigured all te parameters
static_assert(FD_RED_CHANNEL_INDEX >= 0 && FD_RED_CHANNEL_INDEX < 3);
static_assert(FD_ESC_BLACK_THRESHOLD >= 0 && FD_ESC_BLACK_THRESHOLD <= 255);
static_assert(FD_ESC_BLACK_FRACTION > 0.0 && FD_ESC_BLACK_FRACTION <= 1.0);
static_assert(FD_GAUSSIAN_KERNEL_SIZE > 0 && FD_GAUSSIAN_KERNEL_SIZE % 2 == 1);
static_assert(FD_GAUSSIAN_SIGMA >= 0.0);
static_assert(FD_CANNY_LOW_THRESHOLD >= 0.0 &&
              FD_CANNY_HIGH_THRESHOLD > FD_CANNY_LOW_THRESHOLD);
static_assert(FD_CANNY_SOBEL_SIZE == 3 || FD_CANNY_SOBEL_SIZE == 5 ||
              FD_CANNY_SOBEL_SIZE == 7);
static_assert(FD_EDGE_CLOSE_RADIUS_PX >= 0 && FD_EDGE_CLOSE_ITERATIONS >= 1);
static_assert(FD_BORDER_PADDING_PX >= FD_GAUSSIAN_KERNEL_SIZE / 2 +
              FD_CANNY_SOBEL_SIZE / 2 +
              FD_EDGE_CLOSE_RADIUS_PX * FD_EDGE_CLOSE_ITERATIONS + 1);
static_assert(FD_BORDER_RED_VALUE >= 0 && FD_BORDER_RED_VALUE <= 255);
static_assert(FD_MIN_CONTOUR_AREA_FRACTION > 0.0 &&
              FD_MAX_CONTOUR_AREA_FRACTION > FD_MIN_CONTOUR_AREA_FRACTION &&
              FD_MAX_CONTOUR_AREA_FRACTION <= 1.0);
static_assert(FD_MIN_CONTOUR_POINTS >= 3);
static_assert(FD_MIN_HAND_CONTRAST > 0.0 && FD_MIN_HAND_CONTRAST < 255.0);
static_assert(FD_MIN_FIST_AREA_FRACTION >= FD_MIN_CONTOUR_AREA_FRACTION &&
              FD_MIN_FIST_AREA_FRACTION < FD_MAX_CONTOUR_AREA_FRACTION);

static_assert(FD_CALIBRATION_MASK_MARGIN_PX >= 0);
static_assert(FD_MIN_FINGER_CONTOUR_POINTS > 0 && FD_MIN_FINGER_DEPTH_PX >= 0.0);
static_assert(FD_MIN_PALM_CONTACT_FRACTION > 0.0 &&
              FD_MIN_PALM_CONTACT_FRACTION <= 1.0);
static_assert(FD_MAX_ZERO_OUTSIDE_POINTS >= 0);
static_assert(FD_PALM_CONTOUR_SCALE >= 1.0);
static_assert(FD_CALIBRATION_MASK_MARGIN_PX >= 0);

bool FingerDetector::isValidImage(const cv::Mat& image)
{
    return !image.empty() && image.dims == 2 && image.type() == CV_8UC3;
}

bool FingerDetector::isEscape(const cv::Mat& image)
{
    // cv::inRange evaluates all three channels on the SAME pixel.
    // This differs from requiring 95% black independently per channel.
    cv::Mat black;
    cv::inRange(image, cv::Scalar::all(0),
                cv::Scalar::all(FD_ESC_BLACK_THRESHOLD), black);

    const double fraction = static_cast<double>(cv::countNonZero(black))
                          / static_cast<double>(image.total());
    return fraction >= FD_ESC_BLACK_FRACTION;
}

// The channel used for hand recognition, with the sensor noise smoothed.
cv::Mat FingerDetector::brightness(const cv::Mat& image)
{
    cv::Mat red;
    cv::extractChannel(image, red, FD_RED_CHANNEL_INDEX);
    cv::GaussianBlur(red, red,
                     cv::Size(FD_GAUSSIAN_KERNEL_SIZE,
                              FD_GAUSSIAN_KERNEL_SIZE),
                     FD_GAUSSIAN_SIGMA);
    return red;
}

ImageDelta FingerDetector::compareImages(const cv::Mat& image,
                                         const cv::Mat& reference)
{
    const cv::Mat a = brightness(image);
    const cv::Mat b = brightness(reference);

    cv::Mat difference;
    cv::absdiff(a, b, difference);

    cv::Scalar meanA, meanB, stddevA, stddevB;
    cv::meanStdDev(a, meanA, stddevA);
    cv::meanStdDev(b, meanB, stddevB);

    // Covariance: mean of the products minus the product of the means.
    const double covariance =
        a.dot(b) / static_cast<double>(a.total()) - meanA[0] * meanB[0];

    const double correlation =
        (covariance + FD_CORRELATION_NOISE)
        / (stddevA[0] * stddevB[0] + FD_CORRELATION_NOISE);

    const double changed =
        static_cast<double>(cv::countNonZero(difference > FD_CHANGED_PIXEL))
        / static_cast<double>(difference.total());

    return {cv::mean(difference)[0], correlation, changed,
            meanA[0] / std::max(meanB[0], 1.0)};
}

void FingerDetector::setBackground(const cv::Mat& image)
{
    if (image.empty())
        background_.release();
    else
        background_ = brightness(image);
}

// Turns the hand white and everything else black.
// Returns false if the image has no clear bright object.
bool FingerDetector::separateHand(cv::Mat& red)
{
    // Otsu's method picks the value that best splits the pixels into a dark
    // group and a bright group, so it follows the lighting of each image.
    cv::Mat hand;
    const double split = cv::threshold(red, hand, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
    cv::threshold(red, hand, split * FD_OTSU_SCALE, 255, cv::THRESH_BINARY);

    // Otsu always finds two groups, even in an empty image, so check that
    // they really differ.
    const double handMean = cv::mean(red, hand)[0];
    const double backgroundMean = cv::mean(red, ~hand)[0];

    red = hand;
    return handMean - backgroundMean >= FD_MIN_HAND_CONTRAST;
}

//custum morpholgical closing operation to produce better results
void FingerDetector::customClosing(cv::Mat& edges)
{
    if (FD_EDGE_CLOSE_RADIUS_PX == 0)
        return;

    const int size = 2 * FD_EDGE_CLOSE_RADIUS_PX + 1;

    const cv::Mat kernel1 = cv::getStructuringElement(
        cv::MORPH_RECT, cv::Size(size, size));

    const cv::Mat kernel2 = cv::getStructuringElement(
        cv::MORPH_CROSS, cv::Size(size, size));

    cv::dilate(edges, edges, kernel1,
               cv::Point(-1, -1), FD_EDGE_CLOSE_ITERATIONS);

    cv::erode(edges, edges, kernel2,
              cv::Point(-1, -1), FD_EDGE_CLOSE_ITERATIONS);
}

FingerDetector::Contour FingerDetector::findHandContour(const cv::Mat& image) const
{
    // 1. Use ONLY the red channel for hand recognition, without noise.
    cv::Mat red = brightness(image);

    // Remove everything that is not brighter than the empty scene. A shadow
    // of the hand is darker than it, so it is removed as well.
    if (background_.size() == red.size()) {
        cv::Mat brighter;
        cv::subtract(red, background_, brighter); // negative becomes 0
        red.setTo(0, brighter < FD_BACKGROUND_MARGIN);
    }

    // 2. Separate the hand from the background.
    //    A blurry hand edge or a gray background would otherwise leave
    //    gaps in the Canny edges, or an edge around the whole frame.
    if (!separateHand(red))
        return Contour();

    // 3. Add an artificial dark border, then apply Canny edge detection.
    //    A finger/forearm leaving the image is followed along the frame
    //    instead of splitting its contour into unrelated pieces.
    cv::Mat padded, edges;
    cv::copyMakeBorder(red, padded,
                       FD_BORDER_PADDING_PX, FD_BORDER_PADDING_PX,
                       FD_BORDER_PADDING_PX, FD_BORDER_PADDING_PX,
                       cv::BORDER_CONSTANT | cv::BORDER_ISOLATED,
                       cv::Scalar(FD_BORDER_RED_VALUE));
    cv::Canny(padded, edges,
              FD_CANNY_LOW_THRESHOLD, FD_CANNY_HIGH_THRESHOLD,
              FD_CANNY_SOBEL_SIZE, FD_CANNY_L2_GRADIENT);

    // 4. Bridge small gaps in edges caused by sensor noise.
    customClosing(edges);

    // 5. CHAIN_APPROX_NONE preserves every boundary pixel in order.
    //    RETR_LIST also lets us reject an accidental full-frame outline
    //    without losing a genuine contour enclosed by it.

    std::vector<Contour> contours;
    cv::findContours(edges, contours, cv::RETR_LIST, cv::CHAIN_APPROX_NONE);

    const double frameArea = static_cast<double>(image.total());
    double largestArea = 0.0;
    Contour largest;

    for (const Contour& contour : contours) {
        if (contour.size() < static_cast<std::size_t>(FD_MIN_CONTOUR_POINTS))
            continue;

        // Reject edge fragments by enclosed area, not length alone.
        const double area = cv::contourArea(contour); //shoelace formual
        if (area < frameArea * FD_MIN_CONTOUR_AREA_FRACTION ||
            area > frameArea * FD_MAX_CONTOUR_AREA_FRACTION)
            continue;

        if (area > largestArea) {
            largestArea = area;
            largest = contour;
        }
    }

    return largest;
}

cv::Point2f FingerDetector::meanPoint(const Contour& points)
{
    // k=1 clustering reduces to the arithmetic mean of all points.
    double x = 0.0, y = 0.0;
    for (const cv::Point& p : points) {
        x += p.x;
        y += p.y;
    }
    return cv::Point2f(static_cast<float>(x / points.size()),
                       static_cast<float>(y / points.size()));
}

double FingerDetector::quantile(std::vector<double> values, double fraction)
{
    std::sort(values.begin(), values.end());
    const std::size_t index = static_cast<std::size_t>(
        std::ceil(fraction * values.size()) - 1.0);
    return values[index];
}

void FingerDetector::reset()
{
    calibrated_ = false;
    imageSize_ = cv::Size();
    center_ = cv::Point2f();
    radius_ = 0.0;
    palmMask_.release();
    outsideDistance_.release();
}

bool FingerDetector::calibrate(const cv::Mat& image)
{
    reset();

    if (!isValidImage(image) || isEscape(image))
        return false;

    // 1. Extract the largest valid contour.
    const Contour contour = findHandContour(image);

    if (contour.empty() || cv::contourArea(contour) <
                           image.total() * FD_MIN_FIST_AREA_FRACTION)
        return false;

    // 2. Calculate the center of the contour.
    center_ = meanPoint(contour);

    // 3. Geometrically expand the contour relative to its center.
    Contour expandedContour;
    expandedContour.reserve(contour.size());

    for (const cv::Point& p : contour) {
        const cv::Point2f expandedPoint =
            center_ + (cv::Point2f(p) - center_)
            * static_cast<float>(FD_PALM_CONTOUR_SCALE);

        expandedContour.emplace_back(
            cvRound(expandedPoint.x),
            cvRound(expandedPoint.y)
        );
    }

    // 4. Initialize the calibrated palm mask.
    imageSize_ = image.size();

    const cv::Size paddedSize(
        image.cols + 2 * FD_BORDER_PADDING_PX,
        image.rows + 2 * FD_BORDER_PADDING_PX
    );

    palmMask_ = cv::Mat::zeros(paddedSize, CV_8UC1);

    // 5. Fill the original and expanded contours.
    //    Their union becomes the accepted palm region.
    const std::vector<Contour> original{contour};
    const std::vector<Contour> expanded{expandedContour};

    cv::drawContours(palmMask_, original, 0,
                     cv::Scalar(255), cv::FILLED);

    cv::drawContours(palmMask_, expanded, 0,
                     cv::Scalar(255), cv::FILLED);

        // 6. Expand the palm mask by a fixed pixel margin using dilation.
        if (FD_CALIBRATION_MASK_MARGIN_PX > 0) {
            const int size = 2 * FD_CALIBRATION_MASK_MARGIN_PX + 1;

            const cv::Mat kernel = cv::getStructuringElement(
                cv::MORPH_ELLIPSE,
                cv::Size(size, size)
            );

            cv::dilate(palmMask_, palmMask_, kernel);
        }

    // 7. Precompute each outside pixel's distance
    //    to the final accepted palm region.

    cv::Mat outside;
    cv::bitwise_not(palmMask_, outside);

    cv::distanceTransform(outside, outsideDistance_,
                          cv::DIST_L2, cv::DIST_MASK_3);

    calibrated_ = true;

    return true;
}

int FingerDetector::detect(const cv::Mat& image) const
{
    if (!isValidImage(image))
        return FD_INVALID;

    // ESC deliberately precedes calibration/resolution checks.
    if (isEscape(image))
        return FD_ESC;

    if (!calibrated_ || image.size() != imageSize_)
        return FD_INVALID;

    const Contour contour = findHandContour(image);
    const std::size_t n = contour.size();
    if (n == 0)
        return FD_INVALID;

    // Find any starting point INSIDE the calibrated palm region.
    // Starting inside solves the wrap-around problem of a cyclic contour.
    // simultaniously check that enoguh pxiels are inside the palm area
    std::size_t start = n;
    std::size_t insideCount = 0;

    for (std::size_t i = 0; i < n; ++i) {
        if (palmMask_.at<unsigned char>(contour[i]) != 0) {
            if (start == n)
                start = i;
            ++insideCount;
        }
    }

    if (start == n || static_cast<double>(insideCount) / n <
                      FD_MIN_PALM_CONTACT_FRACTION)
        return FD_INVALID;

    int fingers = 0;
    std::size_t outsideRun = 0;
    std::size_t totalOutside = 0;
    float peakDepth = 0.0f;

    // Traverse exactly one full cycle, ending on the inside start point.
    for (std::size_t step = 1; step <= n; ++step) {
        const cv::Point& p = contour[(start + step) % n];
        const bool inside = palmMask_.at<unsigned char>(p) != 0;

        if (!inside) {
            // Left palm area -> start/continue a finger hypothesis.
            ++outsideRun;
            ++totalOutside;
            peakDepth = std::max(peakDepth, outsideDistance_.at<float>(p)); 
            //verify that at least one pixel in the run is far enough from the contour
        }
        else if (outsideRun > 0) {
            // Re-entered palm area -> accept or discard the hypothesis.
            if (outsideRun >= static_cast<std::size_t>(FD_MIN_FINGER_CONTOUR_POINTS)
                && peakDepth >= FD_MIN_FINGER_DEPTH_PX) {
                ++fingers;
            }

            outsideRun = 0;
            peakDepth = 0.0f;
        }
    }

    // Never clamp an anomalous contour to digit 5.
    if (fingers > FD_MAX_FINGERS)
        return FD_INVALID;

    // A small tolerance permits minor boundary noise around a closed fist.
    // A large unconfirmed excursion is not automatically a digit zero.
    if (fingers == 0 &&
        totalOutside > static_cast<std::size_t>(FD_MAX_ZERO_OUTSIDE_POINTS))
        return FD_INVALID;

    return fingers;
}

cv::Point2f FingerDetector::palmCenter() const
{
    if (!calibrated_)
        return cv::Point2f();
    return center_ - cv::Point2f(FD_BORDER_PADDING_PX, FD_BORDER_PADDING_PX);
}

cv::Mat FingerDetector::palmMask() const
{
    if (!calibrated_)
        return cv::Mat();

    const cv::Rect originalImage(FD_BORDER_PADDING_PX, FD_BORDER_PADDING_PX,
                                 imageSize_.width, imageSize_.height);
    return palmMask_(originalImage).clone();
}

#ifdef CV_TEST_MODE
std::vector<cv::Point> FingerDetector::handBorder(const cv::Mat& image) const
{
    Contour contour = findHandContour(image);

    for (cv::Point& p : contour)
        p -= cv::Point(FD_BORDER_PADDING_PX, FD_BORDER_PADDING_PX);

    return contour;
}
#endif
