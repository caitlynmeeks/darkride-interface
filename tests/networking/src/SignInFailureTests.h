//
//  SignInFailureTests.h
//  tests/networking/src
//
//  Created by servers on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SignInFailureTests_h
#define hifi_SignInFailureTests_h

#pragma once

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

// A sign-in that fails always says why (AccountManager::loginFailedBecause, one of AccountManager::LoginFailure) just
// before loginFailed, whatever the answer was: refused, none, not a sign-in server's, or the server's own trouble.
class SignInFailureTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void aRefusedNameOrPasswordSaysSo();
    void nothingAtTheAddressSaysCantReach();
    void aDroppedConnectionSaysCantReach();
    void aWebPageSaysNotDarkride();
    void aTokenAnswerMissingItsPartsSaysNotDarkride();
    void theServersOwnTroubleSaysSo();
    void tooManyTriesSaysSo();
    void tooManyTriesSaysTheWaitAsked();
    void aBusyServerSaysSoWithItsWait();
    void onlyABusyReasonOnA429Or5xxSaysBusy();
    void aGoodAnswerSignsIn();
    void aServerThatNeverAnswersSaysCantReachInTime();
    void tokensAtLaunchWithoutAllTheirPartsSayNothing();
    void wholeTokensAtLaunchSignIn();
    void tokensAtLaunchWithAnErrorStillFail();

private:
    QTemporaryDir _appData;
};

#endif // hifi_SignInFailureTests_h
