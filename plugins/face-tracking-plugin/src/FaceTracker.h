//
//  FaceTracker.h
//  plugins/face-tracking-plugin/src
//
//  The camera and the face landmarker, on a thread of their own: started when face tracking is switched on, stopped
//  (camera off, models freed) when it's switched off. Each frame's result goes to a listener on that thread. The hand
//  landmarker runs on the same frame after the face, and is loaded, only while hands are switched on too; so does the
//  pose landmarker (the shoulders, for the avatar's chest), on every other frame.
//
//  The camera's frames come through Qt 5's QAbstractVideoSurface, or on Qt 6 through a QVideoSink on a
//  QMediaCaptureSession (Qt 6 has no video surface); the rest is the same on both.
//
//  For tests on a computer without a camera: DARKRIDE_FACE_TRACKING_STILL=<a picture file> gives that picture as every
//  frame instead, or =<a folder of pictures> plays them in name order, over and over, as a 30 fps camera would
//  (FaceTrackingPlugin then also starts switched on). DARKRIDE_FACE_TRACKING_LEAN=0 leaves the body model out (the
//  chest doesn't lean), to measure what the lean costs.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <array>
#include <functional>
#include <vector>
#include <memory>

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QtGlobal>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtMultimedia/QCamera>
#include <QtMultimedia/QVideoFrame>

#include "FaceLandmarker.h"
#include "HandLandmarker.h"
#include "PoseLandmarker.h"

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
class FrameSurface;
#else
class QMediaCaptureSession;
class QVideoSink;
#endif

class FaceTracker : public QObject {
    Q_OBJECT
public:
    enum class Status {
        Off,
        Starting,
        AskingPermission,  // macOS is asking the user whether this app may use the camera
        Blocked,           // the user said no, or the system's settings don't allow it
        NoCamera,
        CameraFailed,
        ModelFailed,
        LookingForFace,
        Tracking,
    };

    struct Output {
        Status status { Status::Off };
        QString detail;  // what failed, for CameraFailed and ModelFailed
        FaceLandmarker::Result result;
        HandLandmarker::Result hands;  // none while hands are off
        PoseLandmarker::Result body;   // the body, on the frames it's looked at (bodyFresh); none while hands are off
        bool bodyFresh { false };
        QSize frameSize;               // the frame's, in pixels: the hands' landmarks are in its pixels
        quint64 frame { 0 };           // counts the frames processed since the start
    };

    using Listener = std::function<void(const Output&)>;

    explicit FaceTracker(Listener listener);
    ~FaceTracker();

    // the cameras there are: each one's id (QCameraInfo::deviceName; on Qt 6 QCameraDevice::id) and its name for people
    static QList<QPair<QString, QString>> cameras();

public slots:
    void start(const QString& cameraId);  // an empty id: the system's default camera
    void stop();
    void setHands(bool on);  // the hand landmarker as well, from now on

private:
    void report(Status status, const QString& detail = QString());
    void checkPermission();
    void openCamera();
    void closeCamera();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    void onCameraStatus(QCamera::Status status);
#endif
    void onFrame(const QVideoFrame& frame, bool bottomToTop);
    void loadHands();
    void loadBody();
    void processLatest();
    void processStill();
    void process(const QImage& image);
    void logFrame(const Output& output, const QImage& frame);

    Listener _listener;
    QString _cameraId;
    std::unique_ptr<FaceLandmarker> _landmarker;
    bool _handsWanted { false };
    std::unique_ptr<HandLandmarker> _handLandmarker;
    std::unique_ptr<PoseLandmarker> _poseLandmarker;  // with the hands
    QCamera* _camera { nullptr };
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    FrameSurface* _surface { nullptr };
    bool _cameraStarted { false };
#else
    QMediaCaptureSession* _session { nullptr };
    QVideoSink* _sink { nullptr };
#endif
    QVideoFrame _latest;
    bool _latestBottomToTop { false };
    bool _processQueued { false };
    QElapsedTimer _sinceProcessed;
    quint64 _frames { 0 };
    quint64 _handsSince { 0 };  // the frame the hand model loaded on: logFrame's hands line is every second at first
    // logFrame's, while hands are on: over the frames since its last hands line, how many had 0, 1 and 2 hands, and the
    // hands found and lost
    std::array<int, 3> _handsFrames {};
    int _handsFound { 0 };
    int _handsLost { 0 };
    int _handsSkipped { 0 };
    // and the body over the same frames: how many it was looked at on, found on and searched for on, and its last
    // shoulder line's tilt (degrees, as the camera sees it)
    int _bodyLooked { 0 };
    int _bodyFound { 0 };
    int _bodySearched { 0 };
    float _bodyRoll { 0.0f };
    // and how readable the camera's picture is, for the log only (numbers, nothing of the picture kept): the hand
    // model's sureness summed over the hands followed, the body's wrists in view (and of those, with no hand followed
    // there), and its elbows looked at (and of those, outside the frame)
    float _handsPresence { 0.0f };
    float _handsSureness { 0.0f };
    int _handsCounted { 0 };
    int _wristsInView { 0 };
    int _wristsMissed { 0 };
    int _elbowsLooked { 0 };
    int _elbowsOut { 0 };
    std::vector<float> _bodyTimes;   // the body model's last runs' times, ms, for the log
    std::vector<float> _trackerTimes;  // every frame's models, ms, for the log
    int _framesReplaced { 0 };       // camera frames replaced by the next before they were processed, since the log
    int _searchesBrought { 0 };      // palm searches brought forward by the body's wrists, since the log
    std::vector<float> _frameTimes;  // the whole frame's models on those runs
    bool _lowPower { false };  // the computer is in Low Power Mode, as last checked
    QTimer* _permissionCheck { nullptr };  // while macOS asks the user, whether they have answered
    std::vector<QImage> _still;  // DARKRIDE_FACE_TRACKING_STILL's picture or pictures, given in place of the camera's
    size_t _stillNext { 0 };
    QTimer* _stillFrames { nullptr };
};
