#ifdef CV_TEST_MODE

#include "cv_test.hpp"
#include "log.hpp"

#include <opencv2/imgproc.hpp>
#include <sys/stat.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// Images saved after the calibration image, and the time between them.
#define CV_TEST_IMAGES 5
#define CV_TEST_INTERVAL_MS 2000

// Colors in B, G, R order.
static const cv::Scalar RANGE_COLOR(255, 120, 0);  // blue
static const cv::Scalar BORDER_COLOR(0, 255, 255); // yellow

// The current set. Used only by the camera thread.
static bool active = false;
static int images_saved = 0;
static long long start_ms = 0;
static std::string folder;

// Writes an uncompressed 24-bit BMP file. This needs no image library, and
// BMP stores pixels as B, G, R, the same as the camera image.
static bool write_bmp(const std::string& path, const cv::Mat& image)
{
    const uint32_t header_size = 54;
    const uint32_t row_size = (image.cols * 3 + 3) / 4 * 4;
    const uint32_t data_size = row_size * image.rows;

    std::vector<uchar> file(header_size + data_size, 0);

    // BMP numbers are little-endian.
    const auto put = [&file](size_t offset, uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
        {
            file[offset + i] = static_cast<uchar>(value >> (8 * i));
        }
    };

    file[0] = 'B';
    file[1] = 'M';
    put(2, header_size + data_size);
    put(10, header_size);
    put(14, 40); // size of the second header part
    put(18, image.cols);
    put(22, image.rows);
    file[26] = 1;  // color planes
    file[28] = 24; // bits per pixel
    put(34, data_size);

    // Rows are stored from bottom to top.
    for (int y = 0; y < image.rows; ++y)
    {
        const uchar* row = image.ptr<uchar>(image.rows - 1 - y);

        std::copy(row, row + image.cols * 3,
                  file.begin() + header_size + y * row_size);
    }

    FILE* output = fopen(path.c_str(), "wb");

    if (output == nullptr)
    {
        return false;
    }

    const bool written =
        fwrite(file.data(), 1, file.size(), output) == file.size();

    return fclose(output) == 0 && written;
}

// The camera image, with the calibration range tinted and outlined.
static cv::Mat draw_range(const cv::Mat& image, const cv::Mat& range)
{
    cv::Mat colored = image.clone();
    colored.setTo(RANGE_COLOR, range);

    cv::Mat result;
    cv::addWeighted(image, 0.7, colored, 0.3, 0.0, result);

    std::vector<std::vector<cv::Point>> outline;
    cv::findContours(range.clone(), outline,
                     cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);
    cv::drawContours(result, outline, -1, RANGE_COLOR, 2);

    return result;
}

// Only the extracted hand border, on top of the calibration range.
static cv::Mat draw_border(const cv::Mat& range,
                           std::vector<cv::Point> border)
{
    cv::Mat result = cv::Mat::zeros(range.size(), CV_8UC3);
    result.setTo(RANGE_COLOR * 0.5, range);

    // Where the hand leaves the image, the border runs just outside it.
    // Move those points to the image edge, so they are visible.
    for (cv::Point& p : border)
    {
        p.x = std::clamp(p.x, 0, range.cols - 1);
        p.y = std::clamp(p.y, 0, range.rows - 1);
    }

    if (!border.empty())
    {
        cv::polylines(result, border, true, BORDER_COLOR, 1);
    }

    return result;
}

static bool save_pair(const FingerDetector& detector, const cv::Mat& image,
                      const std::string& name)
{
    const cv::Mat range = detector.palmMask();
    const std::string path = folder + "/" + name;

    return write_bmp(path + "_range.bmp", draw_range(image, range)) &&
           write_bmp(path + "_border.bmp",
                     draw_border(range, detector.handBorder(image)));
}

static void stop_after_error()
{
    log_event("CV_TEST failed to save images in %s", folder.c_str());
    active = false;
}

// Packs the folder into one compressed file and deletes the folder.
// The final name appears only when the file is complete.
static void pack_folder()
{
    const std::string name = folder.substr(folder.rfind('/') + 1);
    const std::string command =
        "cd /tmp && tar -cf " + name + ".tar " + name +
        " && gzip -c " + name + ".tar > " + name + ".part"
        " && mv " + name + ".part " + name + ".tar.gz"
        " && rm -r " + name + " " + name + ".tar";

    active = false;

    if (system(command.c_str()) == 0)
    {
        log_event("CV_TEST saved %s.tar.gz", folder.c_str());
    }
    else
    {
        log_event("CV_TEST failed to pack %s", folder.c_str());
    }
}

void cv_test_start(const FingerDetector& detector, const cv::Mat& image,
                   const cv::Mat& empty_image)
{
    // Calibrated again before the previous set was complete.
    if (active)
    {
        pack_folder();
    }

    start_ms = monotonic_ms();
    images_saved = 0;
    folder = "/tmp/cv_test_" + std::to_string(start_ms / 1000);
    active = true;

    if (mkdir(folder.c_str(), 0755) != 0 ||
        !write_bmp(folder + "/0_calibration.bmp", image) ||
        !write_bmp(folder + "/0_empty.bmp", empty_image) ||
        !save_pair(detector, image, "0_calibration"))
    {
        stop_after_error();
        return;
    }

    log_event("CV_TEST started %s", folder.c_str());
}

void cv_test_update(const FingerDetector& detector, const cv::Mat& image)
{
    const long long next_ms =
        start_ms + (images_saved + 1LL) * CV_TEST_INTERVAL_MS;

    if (!active || monotonic_ms() < next_ms)
    {
        return;
    }

    images_saved++;

    // The file name shows what the detector returned for this image.
    const int gesture = detector.detect(image);

    const std::string result =
        gesture == FD_INVALID ? "invalid" :
        gesture == FD_ESC ? "esc" :
        "fingers_" + std::to_string(gesture);

    if (!save_pair(detector, image,
                   std::to_string(images_saved) + "_" + result))
    {
        stop_after_error();
        return;
    }

    if (images_saved == CV_TEST_IMAGES)
    {
        pack_folder();
    }
}

#endif
