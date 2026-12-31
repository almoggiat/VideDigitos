#include "read_camera.hpp"
#include "log.hpp"
#include "threads.hpp"

#include <libcamera/libcamera.h>
#include <libcamera/control_ids.h>
#include <libcamera/formats.h>
#include <libcamera/property_ids.h>
#include <opencv2/imgproc.hpp>

#include <pthread.h>
#include <sys/mman.h>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <vector>

using namespace libcamera;

#define CAMERA_WIDTH 640
#define CAMERA_HEIGHT 480

// Sensor mode of the IMX219 that sees the full width of the lens. The image
// is then scaled down to the size above. Without this, libcamera picks the
// sensor's own 640x480 mode, which sees only the middle 1280x960 of its
// 3280x2464 pixels.
#define SENSOR_WIDTH 1640
#define SENSOR_HEIGHT 1232
#define SENSOR_BIT_DEPTH 10

// Longest time read_camera waits for a usable image. Must stay below
// WORKER_HANG_MS and SHUTDOWN_TIMEOUT_MS (watchdog_thread.cpp).
#define CAMERA_FRAME_TIMEOUT_MS 2000

// Images skipped after a start, while the exposure settles. Without this,
// dark first images could be taken for the ESC gesture.
#define CAMERA_SETTLE_FRAMES 8

struct MappedBuffer
{
    void* memory;
    size_t length;
    const uchar* image;
    size_t image_length;
};

// The settings that decide how bright an image is.
struct Exposure
{
    int time_us = 0;
    float gain = 0;
    float color_gains[2] = {0, 0}; // red, blue
};

// Outside the driver, so they survive a restart of the camera thread.
static bool exposure_fixed = false;
static Exposure fixed_exposure;

// Everything between camera_init and camera_release.
class CameraDriver
{
public:
    CameraDriver();
    ~CameraDriver();

    bool start();
    bool read(cv::Mat& image);
    void change_exposure();

private:
    void request_completed(Request* request);
    Request* wait_for_request(const struct timespec& deadline);
    bool map_buffer(FrameBuffer* buffer);
    bool copy_image(FrameBuffer* buffer, cv::Mat& image);

    CameraManager manager;
    std::shared_ptr<Camera> camera;
    std::unique_ptr<CameraConfiguration> config;
    std::unique_ptr<FrameBufferAllocator> allocator;
    std::vector<std::unique_ptr<Request>> requests;
    std::map<FrameBuffer*, MappedBuffer> mapped_buffers;

    bool acquired = false;
    bool connected = false;
    bool started = false;
    int frames_to_skip = CAMERA_SETTLE_FRAMES;

    Exposure last_exposure; // of the last image
    bool exposure_changed = false; // send the new setting to the camera

    // Filled by the libcamera thread, protected by queue_mutex.
    pthread_mutex_t queue_mutex;
    pthread_cond_t queue_ready;
    std::deque<Request*> completed;
};

static std::unique_ptr<CameraDriver> driver;

static bool fail(const char* reason)
{
    fprintf(stderr, "Camera: %s\n", reason);
    return false;
}

// Adds the current exposure setting to the controls for the camera.
static void set_exposure_controls(ControlList& list)
{
    list.set(controls::AeEnable, !exposure_fixed);
    list.set(controls::AwbEnable, !exposure_fixed);

    if (exposure_fixed)
    {
        list.set(controls::ExposureTime, fixed_exposure.time_us);
        list.set(controls::AnalogueGain, fixed_exposure.gain);
        list.set(controls::ColourGains, fixed_exposure.color_gains);
    }
}

CameraDriver::CameraDriver()
{
    // Measure timeouts with CLOCK_MONOTONIC, like the rest of the system.
    pthread_condattr_t attributes;

    pthread_condattr_init(&attributes);
    pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);

    pthread_mutex_init(&queue_mutex, nullptr);
    pthread_cond_init(&queue_ready, &attributes);

    pthread_condattr_destroy(&attributes);
}

CameraDriver::~CameraDriver()
{
    // Stop capture before destroying requests or frame buffers.
    if (started)
    {
        camera->stop();
    }

    if (connected)
    {
        camera->requestCompleted.disconnect(this);
    }

    requests.clear();

    for (const auto& entry : mapped_buffers)
    {
        munmap(entry.second.memory, entry.second.length);
    }

    allocator.reset();
    config.reset();

    if (acquired)
    {
        camera->release();
    }

    camera.reset();
    manager.stop();

    pthread_cond_destroy(&queue_ready);
    pthread_mutex_destroy(&queue_mutex);
}

bool CameraDriver::start()
{
    // 1. Find and acquire the camera.
    if (manager.start() < 0)
    {
        return fail("failed to start libcamera");
    }

    if (manager.cameras().empty())
    {
        return fail("no camera connected");
    }

    camera = manager.cameras().front();

    if (camera->acquire() < 0)
    {
        return fail("failed to acquire the camera");
    }

    acquired = true;

    // 2. Request a small three-channel image.
    config = camera->generateConfiguration({StreamRole::Viewfinder});

    if (!config || config->empty())
    {
        return fail("failed to generate a configuration");
    }

    StreamConfiguration& stream_config = config->at(0);

    stream_config.size = {CAMERA_WIDTH, CAMERA_HEIGHT};

    // Memory byte order B, G, R, as the finger detector expects.
    stream_config.pixelFormat = formats::RGB888;

    // Use the full view of the sensor. validate() fails if it has no such mode.
    SensorConfiguration sensor_config;

    sensor_config.outputSize = {SENSOR_WIDTH, SENSOR_HEIGHT};
    sensor_config.bitDepth = SENSOR_BIT_DEPTH;
    config->sensorConfig = sensor_config;

    if (config->validate() == CameraConfiguration::Invalid ||
        camera->configure(config.get()) < 0)
    {
        return fail("failed to configure the camera");
    }

    // The part of the sensor that is in use, in sensor pixels.
    const auto view = camera->properties().get(properties::ScalerCropMaximum);

    if (view)
    {
        log_event("CAMERA view %ux%u", view->width, view->height);
    }

    // BGR888 (byte order R, G, B) is converted in copy_image.
    if (stream_config.pixelFormat != formats::RGB888 &&
        stream_config.pixelFormat != formats::BGR888)
    {
        return fail("the camera did not provide a packed RGB format");
    }

    // 3. Allocate the buffers, with one request for each.
    Stream* stream = stream_config.stream();

    allocator = std::make_unique<FrameBufferAllocator>(camera);

    if (allocator->allocate(stream) < 0 ||
        allocator->buffers(stream).empty())
    {
        return fail("failed to allocate buffers");
    }

    for (const std::unique_ptr<FrameBuffer>& buffer :
         allocator->buffers(stream))
    {
        std::unique_ptr<Request> request = camera->createRequest();

        if (!map_buffer(buffer.get()) ||
            !request ||
            request->addBuffer(stream, buffer.get()) < 0)
        {
            return fail("failed to create a capture request");
        }

        requests.push_back(std::move(request));
    }

    // 4. Start capturing into all buffers.
    camera->requestCompleted.connect(this, &CameraDriver::request_completed);
    connected = true;

    ControlList start_controls(camera->controls());
    set_exposure_controls(start_controls);

    if (camera->start(&start_controls) < 0)
    {
        return fail("failed to start the camera");
    }

    started = true;

    for (const std::unique_ptr<Request>& request : requests)
    {
        if (camera->queueRequest(request.get()) < 0)
        {
            return fail("failed to queue a capture request");
        }
    }

    return true;
}

bool CameraDriver::map_buffer(FrameBuffer* buffer)
{
    if (buffer->planes().size() != 1)
    {
        return fail("unexpected number of image planes");
    }

    const FrameBuffer::Plane plane = buffer->planes()[0];
    const size_t length = static_cast<size_t>(plane.offset) + plane.length;

    void* memory = mmap(nullptr, length, PROT_READ, MAP_SHARED,
                        plane.fd.get(), 0);

    if (memory == MAP_FAILED)
    {
        return fail("failed to map image memory");
    }

    mapped_buffers[buffer] = {
        memory,
        length,
        static_cast<const uchar*>(memory) + plane.offset,
        plane.length
    };

    return true;
}

// Runs in the libcamera thread.
void CameraDriver::request_completed(Request* request)
{
    // Requests are cancelled only while the camera stops.
    if (request->status() != Request::RequestComplete)
    {
        return;
    }

    pthread_mutex_lock(&queue_mutex);

    completed.push_back(request);
    pthread_cond_signal(&queue_ready);

    pthread_mutex_unlock(&queue_mutex);
}

// Returns the oldest completed request, or nullptr after the deadline.
Request* CameraDriver::wait_for_request(const struct timespec& deadline)
{
    Request* request = nullptr;
    int result = 0;

    pthread_mutex_lock(&queue_mutex);

    while (completed.empty() && result == 0)
    {
        result = pthread_cond_timedwait(&queue_ready, &queue_mutex, &deadline);
    }

    if (!completed.empty())
    {
        request = completed.front();
        completed.pop_front();
    }

    pthread_mutex_unlock(&queue_mutex);

    return request;
}

bool CameraDriver::copy_image(FrameBuffer* buffer, cv::Mat& image)
{
    const StreamConfiguration& stream_config = config->at(0);
    const MappedBuffer& mapped = mapped_buffers[buffer];

    const size_t width = stream_config.size.width;
    const size_t height = stream_config.size.height;
    const size_t stride = stream_config.stride;

    if (width == 0 || height == 0 || stride < width * 3 ||
        mapped.image_length < (height - 1) * stride + width * 3)
    {
        return fail("invalid image size");
    }

    // Uses the camera memory directly, without copying it yet.
    const cv::Mat frame(static_cast<int>(height), static_cast<int>(width),
                        CV_8UC3, const_cast<uchar*>(mapped.image), stride);

    if (stream_config.pixelFormat == formats::BGR888)
    {
        cv::cvtColor(frame, image, cv::COLOR_RGB2BGR);
    }
    else
    {
        frame.copyTo(image);
    }

    return true;
}

// Called with the new value of exposure_fixed already set.
void CameraDriver::change_exposure()
{
    if (exposure_fixed)
    {
        fixed_exposure = last_exposure;

        log_event("CAMERA exposure fixed at %d us, gain %.1f",
                  fixed_exposure.time_us, fixed_exposure.gain);
    }

    exposure_changed = true;
}

bool CameraDriver::read(cv::Mat& image)
{
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);

    deadline.tv_sec += CAMERA_FRAME_TIMEOUT_MS / 1000;
    deadline.tv_nsec += (CAMERA_FRAME_TIMEOUT_MS % 1000) * 1000000L;

    if (deadline.tv_nsec >= 1000000000L)
    {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }

    // Skip damaged images and the first ones after a start.
    const long long end_ms = monotonic_ms() + CAMERA_FRAME_TIMEOUT_MS;

    while (monotonic_ms() < end_ms)
    {
        Request* request = wait_for_request(deadline);

        if (request == nullptr)
        {
            break;
        }

        FrameBuffer* buffer = request->buffers().begin()->second;

        const bool good =
            buffer->metadata().status == FrameMetadata::FrameSuccess;
        const bool use = good && frames_to_skip == 0;

        if (good && frames_to_skip > 0)
        {
            frames_to_skip--;
        }

        const bool copied = use && copy_image(buffer, image);

        // Remember the exposure of this image, for camera_fix_exposure.
        const ControlList& metadata = request->metadata();
        const auto color_gains = metadata.get(controls::ColourGains);

        last_exposure.time_us = metadata.get(controls::ExposureTime).value_or(0);
        last_exposure.gain = metadata.get(controls::AnalogueGain).value_or(0);

        if (color_gains)
        {
            last_exposure.color_gains[0] = (*color_gains)[0];
            last_exposure.color_gains[1] = (*color_gains)[1];
        }

        // The image was copied, so the buffer can be filled again.
        request->reuse(Request::ReuseBuffers);

        // The camera keeps the setting, so one request is enough.
        if (exposure_changed)
        {
            set_exposure_controls(request->controls());
            exposure_changed = false;
        }

        if (camera->queueRequest(request) < 0)
        {
            return fail("failed to queue a capture request");
        }

        if (use)
        {
            return copied;
        }
    }

    return fail("timed out waiting for an image");
}

bool camera_init()
{
    driver = std::make_unique<CameraDriver>();

    if (!driver->start())
    {
        camera_release();
        return false;
    }

    return true;
}

void camera_release()
{
    driver.reset();
}

bool read_camera(cv::Mat& image)
{
    return driver->read(image);
}

void camera_fix_exposure(bool fixed)
{
    if (fixed != exposure_fixed)
    {
        exposure_fixed = fixed;
        driver->change_exposure();
    }
}
