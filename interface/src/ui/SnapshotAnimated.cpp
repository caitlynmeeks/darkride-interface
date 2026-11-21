//
//  SnapshotAnimated.cpp
//  interface/src/ui
//
//  Created by Zach Fox on 11/14/16.
//  Copyright 2016 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "SnapshotAnimated.h"

#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtGui/QImage>
#include <QtConcurrent/QtConcurrentRun>

#include <gif.h>

#include <plugins/DisplayPlugin.h>

#include "Snapshot.h"
#include "SnapshotFrames.h"

QTimer* SnapshotAnimated::snapshotAnimatedTimer = NULL;
qint64 SnapshotAnimated::snapshotAnimatedTimestamp = 0;
qint64 SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp = 0;
bool SnapshotAnimated::snapshotAnimatedTimerRunning = false;
QString SnapshotAnimated::snapshotAnimatedPath;
QString SnapshotAnimated::snapshotStillPath;
QVector<QImage> SnapshotAnimated::snapshotAnimatedFrameVector;
QVector<qint64> SnapshotAnimated::snapshotAnimatedFrameDelayVector;
float SnapshotAnimated::aspectRatio;
QSharedPointer<WindowScriptingInterface> SnapshotAnimated::snapshotAnimatedDM;


Setting::Handle<bool> SnapshotAnimated::alsoTakeAnimatedSnapshot("alsoTakeAnimatedSnapshot", true);
Setting::Handle<float> SnapshotAnimated::snapshotAnimatedDuration("snapshotAnimatedDuration", SNAPSNOT_ANIMATED_DURATION_SECS);

void SnapshotAnimated::saveSnapshotAnimated(QString pathStill, float aspectRatio, QSharedPointer<WindowScriptingInterface> dm) {
    // If we're not in the middle of capturing an animated snapshot...
    if (SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp == 0) {
        SnapshotAnimated::snapshotAnimatedTimer = new QTimer();
        SnapshotAnimated::aspectRatio = aspectRatio;
        SnapshotAnimated::snapshotAnimatedDM = dm;
        // Define the output location of the still and animated snapshots.
        SnapshotAnimated::snapshotStillPath = pathStill;
        // the still's name with .gif in place of its suffix (not "jpg" replaced anywhere in the path)
        QFileInfo stillInfo(pathStill);
        SnapshotAnimated::snapshotAnimatedPath =
            pathStill.isEmpty() ? QString() : stillInfo.path() + "/" + stillInfo.completeBaseName() + ".gif";

        // Ensure the snapshot timer is Precise (attempted millisecond precision)
        SnapshotAnimated::snapshotAnimatedTimer->setTimerType(Qt::PreciseTimer);

        // Connect the snapshotAnimatedTimer QTimer to the lambda slot function
        QObject::connect((SnapshotAnimated::snapshotAnimatedTimer), &QTimer::timeout, captureFrames);

        // Start the snapshotAnimatedTimer QTimer - argument for this is in milliseconds
        SnapshotAnimated::snapshotAnimatedTimerRunning = true;
        SnapshotAnimated::snapshotAnimatedTimer->start(SNAPSNOT_ANIMATED_FRAME_DELAY_MSEC);
    }
}

void SnapshotAnimated::captureFrames() {
    if (SnapshotAnimated::snapshotAnimatedTimerRunning) {
        qApp->getSnapshotRequests().add(std::make_tuple([](const QImage& snapshot) {
            // Get a screenshot from the display, then scale the screenshot down,
            // then convert it to the image format the GIF library needs,
            // then save all that to the QImage named "frame"
            QImage frame = snapshot.scaledToWidth(SNAPSNOT_ANIMATED_WIDTH);
            SnapshotAnimated::snapshotAnimatedFrameVector.append(frame);

            // If that was the first frame...
            if (SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp == 0) {
                // Record the current frame timestamp
                SnapshotAnimated::snapshotAnimatedTimestamp = QDateTime::currentMSecsSinceEpoch();
                // Record the first frame timestamp
                SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp = SnapshotAnimated::snapshotAnimatedTimestamp;
                SnapshotAnimated::snapshotAnimatedFrameDelayVector.append(SNAPSNOT_ANIMATED_FRAME_DELAY_MSEC / 10);
                // If this is an intermediate or the final frame...
            } else {
                // Push the current frame delay onto the vector
                SnapshotAnimated::snapshotAnimatedFrameDelayVector.append(round(((float)(QDateTime::currentMSecsSinceEpoch() - SnapshotAnimated::snapshotAnimatedTimestamp)) / 10));
                // Record the current frame timestamp
                SnapshotAnimated::snapshotAnimatedTimestamp = QDateTime::currentMSecsSinceEpoch();

                // If that was the last frame...
                if ((SnapshotAnimated::snapshotAnimatedTimestamp - SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp) >= (SnapshotAnimated::snapshotAnimatedDuration.get() * MSECS_PER_SECOND)) {
                    SnapshotAnimated::snapshotAnimatedTimerRunning = false;
                }
            }
        }, SnapshotAnimated::aspectRatio, true));
    } else {
        // Notify the user that we're processing the snapshot
        // This also pops up the "Share" dialog. The unprocessed GIF will be visualized as a loading icon until processingGifCompleted() is called.
        emit SnapshotAnimated::snapshotAnimatedDM->processingGifStarted(SnapshotAnimated::snapshotStillPath);

        // Kick off the thread that'll pack the frames into the GIF
        QtConcurrent::run(processFrames);
        // Stop the snapshot QTimer. This action by itself DOES NOT GUARANTEE
        // that the slot will not be called again in the future.
        // See: http://lists.qt-project.org/pipermail/qt-interest-old/2009-October/013926.html
        SnapshotAnimated::snapshotAnimatedTimer->stop();
        delete SnapshotAnimated::snapshotAnimatedTimer;
    }
}

void SnapshotAnimated::clearTempVariables() {
    // Clear out the frame and frame delay vectors.
    // Also release the memory not required to store the items.
    SnapshotAnimated::snapshotAnimatedFrameVector.clear();
    SnapshotAnimated::snapshotAnimatedFrameVector.squeeze();
    SnapshotAnimated::snapshotAnimatedFrameDelayVector.clear();
    SnapshotAnimated::snapshotAnimatedFrameDelayVector.squeeze();
    // Reset the current frame timestamp
    SnapshotAnimated::snapshotAnimatedTimestamp = 0;
    SnapshotAnimated::snapshotAnimatedFirstFrameTimestamp = 0;
}

void SnapshotAnimated::processFrames() {
    // every frame written has the first one's size; a frame of another size or with no picture is left out
    QSize size;
    const QVector<int> frames = snapshotframes::usable(SnapshotAnimated::snapshotAnimatedFrameVector, size);
    if (frames.isEmpty()) {
        SnapshotAnimated::clearTempVariables();
        qDebug() << "Animated snapshot has no frame with a picture - no GIF written.";
        // the wait for the GIF ends: said, and processingGifCompleted with no path
        Snapshot::sayFailed(snapshotwords::Failure::NoGifFrames);
        emit SnapshotAnimated::snapshotAnimatedDM->processingGifCompleted(QString());
        return;
    }
    if (frames.size() != SnapshotAnimated::snapshotAnimatedFrameVector.size()) {
        qDebug() << "Animated snapshot:" << (SnapshotAnimated::snapshotAnimatedFrameVector.size() - frames.size())
                 << "frame(s) left out (no picture, or another size than the first)";
    }
    const uint32_t width = size.width();
    const uint32_t height = size.height();

    GifWriter snapshotAnimatedGifWriter;

    // Create the GIF from the temporary files
    // Write out the header and beginning of the GIF file
    if (!GifBegin(
        &snapshotAnimatedGifWriter,
        qPrintable(SnapshotAnimated::snapshotAnimatedPath),
        width,
        height,
        1)) { // "1" means "yes there is a delay" with this gif.h library.

        SnapshotAnimated::clearTempVariables();
        qDebug() << "Animated snapshot header failed to write - aborting GIF processing.";
        Snapshot::sayFailed(snapshotwords::Failure::NotSaved);
        emit SnapshotAnimated::snapshotAnimatedDM->processingGifCompleted(QString());
        return;
    }
    for (const int itr : frames) {
        // the converted picture is kept until its frame is written
        const QImage pixels = SnapshotAnimated::snapshotAnimatedFrameVector[itr].convertToFormat(QImage::Format_RGBA8888);
        if (pixels.isNull() || pixels.size() != size) {
            continue;
        }
        const uint32_t delay = itr < SnapshotAnimated::snapshotAnimatedFrameDelayVector.size()
            ? SnapshotAnimated::snapshotAnimatedFrameDelayVector[itr] : 0;
        GifWriteFrame(&(snapshotAnimatedGifWriter), (uint8_t*)pixels.constBits(), width, height, delay);
    }
    // Write out the end of the GIF
    GifEnd(&(snapshotAnimatedGifWriter));

    SnapshotAnimated::clearTempVariables();
    
    // Update the "Share" dialog with the processed GIF.
    emit SnapshotAnimated::snapshotAnimatedDM->processingGifCompleted(SnapshotAnimated::snapshotAnimatedPath);
    // and the GIF goes where its still went: to the user's files, or it stays on this computer
    DependencyManager::get<Snapshot>()->storeSnapshot(SnapshotAnimated::snapshotAnimatedPath);
}
