//
//  FaceTracker.cpp
//  plugins/face-tracking-plugin/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FaceTracker.h"

#include <algorithm>
#include <climits>
#include <cstring>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLoggingCategory>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <QtMultimedia/QAbstractVideoSurface>
#include <QtMultimedia/QCameraInfo>
#include <QtMultimedia/QCameraViewfinderSettings>
#include <QtMultimedia/QVideoSurfaceFormat>
#else
#include <QtCore/QCoreApplication>
#include <QtCore/QPermissions>
#include <QtMultimedia/QCameraDevice>
#include <QtMultimedia/QCameraFormat>
#include <QtMultimedia/QMediaCaptureSession>
#include <QtMultimedia/QMediaDevices>
#include <QtMultimedia/QVideoFrameFormat>
#include <QtMultimedia/QVideoSink>
#endif

#include "CameraPermission.h"
#include "LowPowerMode.h"

Q_LOGGING_CATEGORY(faceTracking, "darkride.facetracking")

namespace {

const char* MODEL_RESOURCE = ":/face-tracking/face_landmarker.task";
const char* HAND_MODEL_RESOURCE = ":/face-tracking/hand_landmarker.task";
const char* POSE_MODEL_RESOURCE = ":/face-tracking/pose_landmarker_lite.task";
// the body model looks at every this many frames (about 15 a second): a chest moves slower than a hand
const quint64 BODY_EVERY = 2;
const int MODEL_THREADS = 2;
const char* MODEL_THREADS_VARIABLE = "DARKRIDE_FACE_TRACKING_MODEL_THREADS";  // another count, for measurements
const int MIN_FRAME_INTERVAL_MS = 25;  // about 30 frames a second, at most, whatever the camera gives
const int PERMISSION_CHECK_MS = 500;
const char* STILL_VARIABLE = "DARKRIDE_FACE_TRACKING_STILL";
const char* LOW_POWER_VARIABLE = "DARKRIDE_FACE_TRACKING_LOW_POWER";  // 1: as in Low Power Mode, for tests
// 0: the chest doesn't lean (the body model isn't loaded), for measurements of what the lean costs
const char* LEAN_VARIABLE = "DARKRIDE_FACE_TRACKING_LEAN";
const size_t TRACKER_TIMES_LOG_EVERY = 300;  // frames (about 10 s): the tracker's time a frame, for measurements
const char* ARMS_VARIABLE = "DARKRIDE_FACE_TRACKING_ARMS";  // 0: no arms from the body model (a measurement's A side)
const size_t MODEL_TIMES_LOG_EVERY = 150;  // runs of the body model (about 10 s): their times' median and 95th percentile
const quint64 LOW_POWER_CHECK_EVERY = 30;  // frames, about a second
const int STILL_FRAME_MS = 33;
// the face needs no more than this, and a smaller frame costs less to copy
const QSize WANTED_RESOLUTION(640, 480);
const qreal MIN_FRAME_RATE = 24.0;

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
const QList<QVideoFrame::PixelFormat> FRAME_FORMATS = {
    QVideoFrame::Format_RGB32,   QVideoFrame::Format_ARGB32, QVideoFrame::Format_BGRA32, QVideoFrame::Format_BGR32,
    QVideoFrame::Format_NV12,    QVideoFrame::Format_NV21,   QVideoFrame::Format_YUV420P, QVideoFrame::Format_YV12,
    QVideoFrame::Format_UYVY,    QVideoFrame::Format_YUYV,   QVideoFrame::Format_RGB24,   QVideoFrame::Format_BGR24,
};
#else
// Windows lists a virtual camera (a headset app's, a streaming app's) as a software device, "\\?\swd#..." (Windows 11's
// virtual cameras) or "\\?\root#...", and a webcam by its bus, "\\?\usb#..."
bool isVirtualCamera(const QCameraDevice& camera) {
    const QString id = QString::fromUtf8(camera.id());
    return id.startsWith("\\\\?\\swd#", Qt::CaseInsensitive) || id.startsWith("\\\\?\\root#", Qt::CaseInsensitive);
}
#endif

int modelThreads() {
    const int threads = qEnvironmentVariableIntValue(MODEL_THREADS_VARIABLE);
    return threads > 0 ? threads : MODEL_THREADS;
}

}  // namespace

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
// The camera's frames, as they come; nothing is drawn.
class FrameSurface : public QAbstractVideoSurface {
public:
    using Callback = std::function<void(const QVideoFrame& frame, bool bottomToTop)>;

    FrameSurface(Callback callback, QObject* parent) : QAbstractVideoSurface(parent), _callback(callback) {}

    QList<QVideoFrame::PixelFormat> supportedPixelFormats(QAbstractVideoBuffer::HandleType type) const override {
        return type == QAbstractVideoBuffer::NoHandle ? FRAME_FORMATS : QList<QVideoFrame::PixelFormat>();
    }

    bool start(const QVideoSurfaceFormat& format) override {
        // DirectShow's frames come bottom row first
        _bottomToTop = format.scanLineDirection() == QVideoSurfaceFormat::BottomToTop;
        return QAbstractVideoSurface::start(format);
    }

    bool present(const QVideoFrame& frame) override {
        _callback(frame, _bottomToTop);
        return true;
    }

private:
    Callback _callback;
    bool _bottomToTop { false };
};
#endif

FaceTracker::FaceTracker(Listener listener) : _listener(listener) {
}

FaceTracker::~FaceTracker() {
    // no report: whoever listens may be going too
    closeCamera();
}

QList<QPair<QString, QString>> FaceTracker::cameras() {
    QList<QPair<QString, QString>> list;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    for (const QCameraInfo& info : QCameraInfo::availableCameras()) {
        list << qMakePair(info.deviceName(), info.description());
    }
#else
    for (const QCameraDevice& camera : QMediaDevices::videoInputs()) {
        list << qMakePair(QString::fromUtf8(camera.id()), camera.description());
    }
#endif
    return list;
}

void FaceTracker::report(Status status, const QString& detail) {
    Output output;
    output.status = status;
    output.detail = detail;
    output.frame = _frames;
    _listener(output);
}

void FaceTracker::start(const QString& cameraId) {
    closeCamera();
    _cameraId = cameraId;
    _frames = 0;
    _handsFrames = {};
    _handsFound = 0;
    _handsLost = 0;
    _bodyLooked = 0;
    _bodyFound = 0;
    _bodySearched = 0;
    report(Status::Starting);

    // the models load only while tracking is on, and are freed when it stops
    QFile file(MODEL_RESOURCE);
    if (!file.open(QIODevice::ReadOnly)) {
        report(Status::ModelFailed, "the face model isn't in this build");
        return;
    }
    auto landmarker = std::make_unique<FaceLandmarker>();
    QString error;
    if (!landmarker->load(file.readAll(), modelThreads(), error)) {
        qCWarning(faceTracking) << "the face model didn't load:" << error;
        report(Status::ModelFailed, error);
        return;
    }
    _landmarker = std::move(landmarker);
    if (_handsWanted) {
        loadHands();
        loadBody();
    }

    const QString still = qEnvironmentVariable(STILL_VARIABLE);
    if (!still.isEmpty()) {
        QStringList paths { still };
        if (QFileInfo(still).isDir()) {
            const QDir folder(still);
            paths.clear();
            for (const QString& name : folder.entryList(QDir::Files, QDir::Name)) {
                paths << folder.filePath(name);
            }
        }
        for (const QString& path : paths) {
            QImage picture(path);
            if (picture.isNull()) {
                report(Status::CameraFailed, "DARKRIDE_FACE_TRACKING_STILL isn't a picture: " + path);
                _still.clear();
                return;
            }
            _still.push_back(picture.convertToFormat(QImage::Format_RGB32));
        }
        if (_still.empty()) {
            report(Status::CameraFailed, "DARKRIDE_FACE_TRACKING_STILL has no pictures: " + still);
            return;
        }
        _stillNext = 0;
        qCInfo(faceTracking) << "a still picture in place of the camera:" << still;
        _stillFrames = new QTimer(this);
        connect(_stillFrames, &QTimer::timeout, this, &FaceTracker::processStill);
        _stillFrames->start(STILL_FRAME_MS);
        report(Status::LookingForFace);
        return;
    }

    switch (cameraPermission()) {
        case CameraPermission::Granted:
            openCamera();
            break;
        case CameraPermission::Denied:
            report(Status::Blocked);
            break;
        case CameraPermission::NotAsked:
            report(Status::AskingPermission);
            askCameraPermission();
            _permissionCheck = new QTimer(this);
            connect(_permissionCheck, &QTimer::timeout, this, &FaceTracker::checkPermission);
            _permissionCheck->start(PERMISSION_CHECK_MS);
            break;
    }
}

void FaceTracker::checkPermission() {
    const CameraPermission permission = cameraPermission();
    if (permission == CameraPermission::NotAsked) {
        return;
    }
    _permissionCheck->deleteLater();
    _permissionCheck = nullptr;
    if (permission == CameraPermission::Granted) {
        openCamera();
    } else {
        report(Status::Blocked);
    }
}

void FaceTracker::stop() {
    closeCamera();
    report(Status::Off);
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
void FaceTracker::openCamera() {
    QCameraInfo info;
    const QList<QCameraInfo> cameras = QCameraInfo::availableCameras();
    for (const QCameraInfo& camera : cameras) {
        if (camera.deviceName() == _cameraId) {
            info = camera;
        }
    }
    if (info.isNull()) {
        // none chosen, or the chosen one is gone: the system's default, but a real camera before a virtual one. On
        // Windows the default is whichever DirectShow lists first, and that can be a virtual camera ("@device:sw:...",
        // a headset app's or a streaming app's) ahead of the real webcam ("@device:pnp:...")
        info = QCameraInfo::defaultCamera();
        if (info.deviceName().startsWith("@device:sw:")) {
            for (const QCameraInfo& camera : cameras) {
                if (camera.deviceName().startsWith("@device:pnp:")) {
                    info = camera;
                    break;
                }
            }
        }
    }
    if (info.isNull()) {
        report(Status::NoCamera);
        return;
    }
    _camera = new QCamera(info, this);
    _cameraStarted = false;
    _surface = new FrameSurface([this](const QVideoFrame& frame, bool bottomToTop) { onFrame(frame, bottomToTop); }, this);
    connect(_camera, &QCamera::statusChanged, this, &FaceTracker::onCameraStatus);
    connect(_camera, &QCamera::errorOccurred, this, [this](QCamera::Error) {
        qCWarning(faceTracking) << "the camera failed:" << _camera->errorString();
        report(Status::CameraFailed, _camera->errorString());
    });
    _camera->setCaptureMode(QCamera::CaptureViewfinder);
    _camera->setViewfinder(_surface);
    // loaded first, so it can say which sizes it has; started once it has
    _camera->load();
}

void FaceTracker::onCameraStatus(QCamera::Status status) {
    if (status == QCamera::LoadedStatus && !_cameraStarted) {
        _cameraStarted = true;
        // the size nearest 640 x 480 that keeps up at least 24 frames a second, in a format the surface takes
        QCameraViewfinderSettings best;
        int bestDistance = INT_MAX;
        for (const QCameraViewfinderSettings& settings : _camera->supportedViewfinderSettings()) {
            if (settings.maximumFrameRate() < MIN_FRAME_RATE ||
                (settings.pixelFormat() != QVideoFrame::Format_Invalid && !FRAME_FORMATS.contains(settings.pixelFormat()))) {
                continue;
            }
            const QSize size = settings.resolution();
            const int distance = std::abs(size.width() - WANTED_RESOLUTION.width()) +
                                 std::abs(size.height() - WANTED_RESOLUTION.height());
            if (distance < bestDistance) {
                best = settings;
                bestDistance = distance;
            }
        }
        if (!best.isNull()) {
            qCDebug(faceTracking) << "camera" << best.resolution() << best.maximumFrameRate() << "fps" << best.pixelFormat();
            _camera->setViewfinderSettings(best);
        }
        // started once load() has returned, not from in here: Windows' camera (DirectShow) says Loaded from inside
        // load(), and a start from there is undone when load() finishes (it stops the preview before the first frame)
        QCamera* camera = _camera;
        QTimer::singleShot(0, camera, [camera] { camera->start(); });
    } else if (status == QCamera::ActiveStatus) {
        report(Status::LookingForFace);
    }
}
#else
void FaceTracker::openCamera() {
#if defined(Q_OS_MAC) && QT_CONFIG(permissions)
    // Qt 6's Mac camera starts only when Qt's own permission check says yes, and that check needs Qt's camera permission
    // plugin (QDarwinCameraPermissionPlugin) linked into the app; without it the camera stays off and says nothing
    if (qApp->checkPermission(QCameraPermission()) != Qt::PermissionStatus::Granted) {
        qCWarning(faceTracking) << "the camera is allowed, but Qt's permission check says no: Qt's camera permission"
                                << "plugin isn't linked into this app";
        report(Status::CameraFailed, "Qt's camera permission plugin isn't in this build");
        return;
    }
#endif
    QCameraDevice device;
    const QList<QCameraDevice> cameras = QMediaDevices::videoInputs();
    for (const QCameraDevice& camera : cameras) {
        const QString id = QString::fromUtf8(camera.id());
        // a camera chosen on Qt 5 keeps its id on the Mac; on Windows Qt 5's was DirectShow's "@device:pnp:<the path>",
        // and the path is Qt 6's id
        if (id == _cameraId ||
            (_cameraId.startsWith("@device:pnp:") && _cameraId.mid(12).compare(id, Qt::CaseInsensitive) == 0)) {
            device = camera;
        }
    }
    if (device.isNull()) {
        // none chosen, or the chosen one is gone: the system's default, but a real camera before a virtual one
        device = QMediaDevices::defaultVideoInput();
        if (isVirtualCamera(device)) {
            for (const QCameraDevice& camera : cameras) {
                if (!isVirtualCamera(camera)) {
                    device = camera;
                    break;
                }
            }
        }
    }
    if (device.isNull()) {
        report(Status::NoCamera);
        return;
    }
    _camera = new QCamera(device, this);

    // the size nearest 640 x 480 that keeps up at least 24 frames a second; of two such, the one that isn't JPEG (each
    // JPEG frame is decoded). Qt 6 turns any of the camera's formats into a picture
    QCameraFormat best;
    int bestScore = INT_MAX;
    for (const QCameraFormat& format : device.videoFormats()) {
        if (format.maxFrameRate() < MIN_FRAME_RATE) {
            continue;
        }
        const QSize size = format.resolution();
        const int distance = std::abs(size.width() - WANTED_RESOLUTION.width()) +
                             std::abs(size.height() - WANTED_RESOLUTION.height());
        const int score = 2 * distance + (format.pixelFormat() == QVideoFrameFormat::Format_Jpeg ? 1 : 0);
        if (score < bestScore) {
            best = format;
            bestScore = score;
        }
    }
    if (!best.isNull()) {
        qCDebug(faceTracking) << "camera" << best.resolution() << best.maxFrameRate() << "fps" << best.pixelFormat();
        _camera->setCameraFormat(best);
    }

    _sink = new QVideoSink(this);
    _session = new QMediaCaptureSession(this);
    _session->setCamera(_camera);
    _session->setVideoSink(_sink);
    // the frames come on the camera's own thread, and are queued to this one. QVideoFrame::toImage applies the frame's
    // scan-line direction (Windows' bottom-row-first frames), so none is passed on
    connect(_sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame& frame) {
        if (_camera) {  // not one queued before the camera closed
            onFrame(frame, false);
        }
    });
    connect(_camera, &QCamera::activeChanged, this, [this](bool active) {
        if (active) {
            report(Status::LookingForFace);
        }
    });
    connect(_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString& message) {
        qCWarning(faceTracking) << "the camera failed:" << message;
        report(Status::CameraFailed, message);
    });
    _camera->start();
}
#endif

void FaceTracker::onFrame(const QVideoFrame& frame, bool bottomToTop) {
    // the latest frame only: one that comes while another is processed replaces the one waiting
    if (_processQueued) {
        _framesReplaced++;
    }
    _latest = frame;
    _latestBottomToTop = bottomToTop;
    if (!_processQueued) {
        _processQueued = true;
        QMetaObject::invokeMethod(this, [this] { processLatest(); }, Qt::QueuedConnection);
    }
}

void FaceTracker::processLatest() {
    _processQueued = false;
    if (!_landmarker || !_latest.isValid()) {
        return;
    }
    if (_sinceProcessed.isValid() && _sinceProcessed.elapsed() < MIN_FRAME_INTERVAL_MS) {
        return;
    }
    _sinceProcessed.start();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QImage image = _latest.image();
#else
    QImage image = _latest.toImage();
#endif
    const bool bottomToTop = _latestBottomToTop;
    _latest = QVideoFrame();  // the camera's buffer goes back to it
    if (image.isNull()) {
        return;
    }
    if (bottomToTop) {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        image = image.mirrored(false, true);
#else
        image = image.flipped(Qt::Vertical);
#endif
    }
    process(image);
}

void FaceTracker::processStill() {
    if (!_still.empty()) {
        process(_still[_stillNext++ % _still.size()]);
    }
}

void FaceTracker::process(const QImage& image) {
    // both models read RGB32 as it is: any other format is converted once, here. A camera's frame comes as
    // premultiplied ARGB, which for an opaque picture is RGB32 byte for byte, so it's only looked at as that
    QImage frame;
    if (image.format() == QImage::Format_RGB32 || image.format() == QImage::Format_ARGB32) {
        frame = image;
    } else if (image.format() == QImage::Format_ARGB32_Premultiplied) {
        frame = QImage(image.constBits(), image.width(), image.height(), image.bytesPerLine(), QImage::Format_RGB32);
    } else {
        frame = image.convertToFormat(QImage::Format_RGB32);
    }
    if (_frames == 0) {
        const bool asTheyAre = frame.constBits() == image.constBits();
        qCDebug(faceTracking) << "frames arrive as" << image.format()
                              << (asTheyAre ? "and are used as they are" : "and are converted");
    }
    QElapsedTimer frameTime;
    frameTime.start();
    Output output;
    output.result = _landmarker->process(frame);
    if (_handLandmarker) {
        if (_frames % LOW_POWER_CHECK_EVERY == 0) {
            const bool lowPower = lowPowerMode() || qEnvironmentVariableIntValue(LOW_POWER_VARIABLE) == 1;
            if (lowPower != _lowPower) {
                _lowPower = lowPower;
                qCInfo(faceTracking)
                    << (lowPower ? "Low Power Mode: the hand model skips every other frame while the hands move slowly"
                                 : "Low Power Mode off: the hand model skips frames only while the hands hold still");
            }
            _handLandmarker->setLowPower(_lowPower);
        }
        output.hands = _handLandmarker->process(frame);
    }
    if (_poseLandmarker && _frames % BODY_EVERY == 0) {
        QElapsedTimer bodyTime;
        bodyTime.start();
        output.body = _poseLandmarker->process(frame);
        output.bodyFresh = true;
        // a wrist the body model sees in the frame that no followed hand is on is likely a hand coming into view (lifted
        // from below the frame): the hand model looks for it on the next frame
        static const bool ARMS = qEnvironmentVariable(ARMS_VARIABLE) != "0";
        if (ARMS && _handLandmarker && output.body.found) {
            const float NEAR = 0.1f * std::max(frame.width(), frame.height());
            for (int wrist : { PoseLandmarker::LEFT_WRIST, PoseLandmarker::RIGHT_WRIST }) {
                const glm::vec2 at(output.body.landmarks[wrist]);
                if (output.body.visibility[wrist] < 0.5f || at.x < 0.0f || at.y < 0.0f || at.x > frame.width() ||
                    at.y > frame.height()) {
                    continue;
                }
                const bool followed = std::any_of(output.hands.hands.begin(), output.hands.hands.end(),
                                                  [&](const HandLandmarker::Hand& hand) {
                    return glm::distance(at, glm::vec2(hand.landmarks[HandLandmarker::WRIST])) < NEAR;
                });
                _wristsInView++;
                _wristsMissed += followed ? 0 : 1;
                if (!followed && _handLandmarker->searchSoon()) {
                    _searchesBrought++;
                }
            }
        }
        _bodyTimes.push_back(bodyTime.nsecsElapsed() / 1.0e6f);
        _frameTimes.push_back(frameTime.nsecsElapsed() / 1.0e6f);
        if (_bodyTimes.size() >= MODEL_TIMES_LOG_EVERY) {
            // for measurements: what the body model costs on this tracker's thread, and the whole frame with it
            auto percentiles = [](std::vector<float>& times) {
                std::sort(times.begin(), times.end());
                return QString("median %1 p95 %2").arg(times[times.size() / 2], 0, 'f', 2)
                                                  .arg(times[times.size() * 95 / 100], 0, 'f', 2);
            };
            qCDebug(faceTracking).noquote() << "body model ms over" << _bodyTimes.size() << "runs:"
                                            << percentiles(_bodyTimes) << "; the frame's models with it:"
                                            << percentiles(_frameTimes);
            _bodyTimes.clear();
            _frameTimes.clear();
        }
    }
    _trackerTimes.push_back(frameTime.nsecsElapsed() / 1.0e6f);
    if (_trackerTimes.size() >= TRACKER_TIMES_LOG_EVERY) {
        // for measurements: every frame's models on this tracker's thread, and whether the camera's pace was kept (a
        // played folder of frames waits instead of dropping: the frames over a camera frame's time say it)
        std::vector<float>& times = _trackerTimes;
        std::sort(times.begin(), times.end());
        const float CAMERA_FRAME_MS = 1000.0f / 30.0f;
        const long over = times.end() - std::upper_bound(times.begin(), times.end(), CAMERA_FRAME_MS);
        qCInfo(faceTracking).noquote()
            << QString("tracker ms a frame over %1 frames: median %2 p95 %3 max %4; over a camera frame (33.3 ms): %5;"
                       " camera frames replaced before they were processed: %6; palm searches brought forward: %7")
                   .arg(times.size()).arg(times[times.size() / 2], 0, 'f', 2).arg(times[times.size() * 95 / 100], 0, 'f', 2)
                   .arg(times.back(), 0, 'f', 2).arg(over).arg(_framesReplaced).arg(_searchesBrought);
        times.clear();
        _framesReplaced = 0;
        _searchesBrought = 0;
    }
    output.frameSize = image.size();
    output.frame = ++_frames;
    output.status = output.result.face ? Status::Tracking : Status::LookingForFace;
    logFrame(output, frame);
    _listener(output);
}

void FaceTracker::setHands(bool on) {
    _handsWanted = on;
    if (!on) {
        _handLandmarker.reset();
        _poseLandmarker.reset();
    } else if (_landmarker) {
        if (!_handLandmarker) {
            loadHands();
        }
        if (!_poseLandmarker) {
            loadBody();
        }
    }
}

void FaceTracker::loadHands() {
    // without it the face goes on as before: the hands just aren't tracked
    QFile file(HAND_MODEL_RESOURCE);
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(faceTracking) << "the hand model isn't in this build";
        return;
    }
    auto landmarker = std::make_unique<HandLandmarker>();
    QString error;
    if (!landmarker->load(file.readAll(), modelThreads(), error)) {
        qCWarning(faceTracking) << "the hand model didn't load:" << error;
        return;
    }
    _handLandmarker = std::move(landmarker);
    _handLandmarker->setLowPower(_lowPower);
    _handsSince = _frames;
}

void FaceTracker::loadBody() {
    // without it the hands and the face go on as before: the avatar's chest just doesn't lean
    if (qEnvironmentVariable(LEAN_VARIABLE) == "0") {
        qCInfo(faceTracking) << "the chest's lean is off:" << LEAN_VARIABLE << "is 0";
        return;
    }
    QFile file(POSE_MODEL_RESOURCE);
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(faceTracking) << "the body model isn't in this build";
        return;
    }
    auto landmarker = std::make_unique<PoseLandmarker>();
    QString error;
    if (!landmarker->load(file.readAll(), modelThreads(), error)) {
        qCWarning(faceTracking) << "the body model didn't load:" << error;
        return;
    }
    _poseLandmarker = std::move(landmarker);
}

namespace {

// how readable a frame is, for the log: the face's brightness and contrast (0 to 255: the mean and the spread of its
// grey), the rest of the frame's brightness (a bright window behind the person is backlight), and the shares of the
// frame blown out to white and lost to black. A grid of samples, not every pixel: 1,200 pixels a hands line
QString lightOf(const QImage& frame, const FaceLandmarker::Result& face) {
    const int COLUMNS = 40;
    const int ROWS = 30;
    if (frame.isNull() || (frame.format() != QImage::Format_RGB32 && frame.format() != QImage::Format_ARGB32)) {
        return "light: not measured";
    }
    const glm::vec2 half = face.face ? glm::vec2(0.5f * face.width, 0.65f * face.width) : glm::vec2(-1.0f);
    float faceSum = 0.0f;
    float faceSquares = 0.0f;
    int faceCount = 0;
    float restSum = 0.0f;
    int restCount = 0;
    int blown = 0;
    int black = 0;
    for (int row = 0; row < ROWS; row++) {
        const int y = (2 * row + 1) * frame.height() / (2 * ROWS);
        const QRgb* line = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        for (int column = 0; column < COLUMNS; column++) {
            const int x = (2 * column + 1) * frame.width() / (2 * COLUMNS);
            const float grey = (float)qGray(line[x]);
            blown += grey >= 250.0f ? 1 : 0;
            black += grey <= 5.0f ? 1 : 0;
            if (std::abs(x - face.center.x) < half.x && std::abs(y - face.center.y) < half.y) {
                faceSum += grey;
                faceSquares += grey * grey;
                faceCount++;
            } else {
                restSum += grey;
                restCount++;
            }
        }
    }
    const int all = COLUMNS * ROWS;
    QString text = "light: face ";
    if (faceCount > 0) {
        const float mean = faceSum / faceCount;
        text += QString("%1 contrast %2").arg(mean, 0, 'f', 0)
                    .arg(std::sqrt(std::max(faceSquares / faceCount - mean * mean, 0.0f)), 0, 'f', 0);
    } else {
        text += "none";
    }
    return text + QString(", the rest %1, blown out %2%, black %3%")
                      .arg(restCount > 0 ? restSum / restCount : 0.0f, 0, 'f', 0)
                      .arg(100 * blown / all).arg(100 * black / all);
}

}  // namespace

void FaceTracker::logFrame(const Output& output, const QImage& frame) {
    // the first frame and every 900th (about 30 s): whether there's a face, and a few of its weights, for the log; and
    // while hands are on, every 300th (about 10 s): how steadily they and the body were followed over those frames,
    // the shoulder line's last tilt, and how readable the camera's picture is. Every 30th (about a second) with a
    // still or footage in place of the camera, and in the first 1,800 frames (about a minute) after hands go on
    const quint64 LOG_EVERY = 900;
    const quint64 HANDS_LOG_EVERY = 300;
    const quint64 HANDS_LOG_EVERY_AT_FIRST = 30;
    const quint64 HANDS_FIRST_FRAMES = 1800;
    if (_handLandmarker) {
        const quint64 handsLogEvery = (!_still.empty() || output.frame - _handsSince <= HANDS_FIRST_FRAMES)
                                          ? HANDS_LOG_EVERY_AT_FIRST : HANDS_LOG_EVERY;
        _handsFrames[std::min((int)output.hands.hands.size(), 2)]++;
        _handsFound += output.hands.found;
        _handsLost += output.hands.lost;
        _handsSkipped += output.hands.skipped ? 1 : 0;
        if (!output.hands.skipped) {
            for (const HandLandmarker::Hand& hand : output.hands.hands) {
                _handsPresence += hand.presence;
                _handsSureness += hand.handednessScore;
                _handsCounted++;
            }
        }
        if (output.bodyFresh) {
            _bodyLooked++;
            _bodyFound += output.body.found ? 1 : 0;
            _bodySearched += output.body.searched ? 1 : 0;
            PoseLandmarker::shoulderRoll(output.body, _bodyRoll);
            if (output.body.found) {
                for (int elbow : { PoseLandmarker::LEFT_ELBOW, PoseLandmarker::RIGHT_ELBOW }) {
                    const glm::vec3& at = output.body.landmarks[elbow];
                    _elbowsLooked++;
                    _elbowsOut += (at.x < 0.0f || at.y < 0.0f || at.x > output.frameSize.width() ||
                                   at.y > output.frameSize.height()) ? 1 : 0;
                }
            }
        }
        if (output.frame % handsLogEvery == 0) {
            qCDebug(faceTracking).noquote()
                << "frame" << output.frame << "hands: frames with 0/1/2" << _handsFrames[0] << _handsFrames[1]
                << _handsFrames[2] << "found" << _handsFound << "lost" << _handsLost << "skipped" << _handsSkipped
                << "body: found on" << _bodyFound << "of" << _bodyLooked << "searched" << _bodySearched
                << "shoulders' roll" << _bodyRoll << ";" << lightOf(frame, output.result) << "; hands' sureness:"
                << (_handsCounted > 0 ? QString("presence %1 which hand %2")
                                            .arg(_handsPresence / _handsCounted, 0, 'f', 2)
                                            .arg(_handsSureness / _handsCounted, 0, 'f', 2)
                                      : QString("none"))
                << "; wrists in view with no hand there" << _wristsMissed << "of" << _wristsInView
                << "; elbows outside the frame" << _elbowsOut << "of" << _elbowsLooked;
            _handsPresence = 0.0f;
            _handsSureness = 0.0f;
            _handsCounted = 0;
            _wristsInView = 0;
            _wristsMissed = 0;
            _elbowsLooked = 0;
            _elbowsOut = 0;
            _handsFrames = {};
            _handsFound = 0;
            _handsLost = 0;
            _handsSkipped = 0;
            _bodyLooked = 0;
            _bodyFound = 0;
            _bodySearched = 0;
        }
    }
    if (output.frame % LOG_EVERY != 1) {
        return;
    }
    const auto& weights = output.result.blendshapes;
    auto weight = [&](const char* name) {
        for (int i = 0; i < FaceLandmarker::NUM_BLENDSHAPES; i++) {
            if (strcmp(FaceLandmarker::BLENDSHAPE_NAMES[i], name) == 0) {
                return weights[i];
            }
        }
        return -1.0f;
    };
    qCDebug(faceTracking) << "frame" << output.frame << (output.result.face ? "a face:" : "no face")
                          << "smile" << weight("mouthSmileLeft") << weight("mouthSmileRight") << "jaw" << weight("jawOpen")
                          << "blink" << weight("eyeBlinkLeft") << weight("eyeBlinkRight")
                          << (_handLandmarker ? "hands" : "hands off") << output.hands.hands.size();
}

void FaceTracker::closeCamera() {
    if (_stillFrames) {
        delete _stillFrames;
        _stillFrames = nullptr;
    }
    _still.clear();
    if (_permissionCheck) {
        delete _permissionCheck;
        _permissionCheck = nullptr;
    }
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (_camera) {
        _camera->disconnect(this);
        _camera->stop();
        _camera->unload();
        delete _camera;
        _camera = nullptr;
    }
    delete _surface;
    _surface = nullptr;
#else
    if (_camera) {
        _camera->disconnect(this);
        _camera->stop();
    }
    if (_sink) {
        _sink->disconnect(this);
    }
    delete _session;
    _session = nullptr;
    delete _camera;
    _camera = nullptr;
    delete _sink;
    _sink = nullptr;
#endif
    _latest = QVideoFrame();
    _processQueued = false;
    _sinceProcessed.invalidate();
    _landmarker.reset();
    _handLandmarker.reset();
    _poseLandmarker.reset();
}
