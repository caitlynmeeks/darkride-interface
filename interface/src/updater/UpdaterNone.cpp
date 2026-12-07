//
//  UpdaterNone.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The Updater for builds that don't update themselves: every build made without the DARKRIDE_UPDATER option (Linux,
// developer and PR builds, and Windows until its Velopack half lands). State stays Unavailable: no timer, no network,
// no files, no cost. The Settings section shows only the version line.

#include "Updater.h"

#ifndef DARKRIDE_UPDATER_BACKEND // set by CMake only in builds made to update (DARKRIDE_UPDATER); else this stub

#include <BuildInfo.h>

struct Updater::Private {};

Updater::Updater() : _d(nullptr) {
}

Updater::~Updater() {
}

void Updater::check(bool byHand) {
    Q_UNUSED(byHand);
}

void Updater::restartToUpdate() {
}

bool Updater::quitsByItself() const {
    return false;   // never Ready here, so never asked
}

void Updater::quitWasCancelled() {
}

Updater::State Updater::state() const {
    return State::Unavailable;
}

Updater::FailureKind Updater::failureKind() const {
    return FailureKind::None;
}

int Updater::progress() const {
    return 0;
}

QString Updater::currentVersion() const {
    return BuildInfo::VERSION;
}

bool Updater::testChannel() const {
    return false;
}

bool Updater::cannotWriteHere() const {
    return false;
}

QString Updater::updateVersion() const {
    return QString();
}

QUrl Updater::notesUrl() const {
    return QUrl();
}

QDateTime Updater::lastChecked() const {
    return QDateTime();
}

void Updater::setWorldShown(bool shown) {
    Q_UNUSED(shown);
}

void Updater::setLoading(bool loading) {
    Q_UNUSED(loading);
}

void Updater::setRidingSource(std::function<bool()> rideInView) {
    Q_UNUSED(rideInView);
}

void Updater::start() {
}

#endif // DARKRIDE_UPDATER_BACKEND
