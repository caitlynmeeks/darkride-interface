//
//  LoginDialog.h
//  interface/src/ui
//
//  Created by Bradley Austin Davis on 2015/04/14
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#pragma once

#ifndef hifi_LoginDialog_h
#define hifi_LoginDialog_h

#include <QSet>

#include <OffscreenQmlDialog.h>

extern const QUrl LOGIN_DIALOG;

class LoginDialog : public OffscreenQmlDialog {
    Q_OBJECT
    HIFI_QML_DECL
    // why the last sign-in failed, for the form's sentence (LoggingInBody.qml failureWords): "refused", "cantReach",
    // "notDarkride", "serverTrouble", "tooManyTries" or "busy"; "" when the account manager gave no reason. Set before
    // handleLoginFailed
    Q_PROPERTY(QString failureReason READ failureReason NOTIFY failureReasonChanged)
    // for "tooManyTries" and "busy": the wait the server asked, in whole minutes (1 to 15), or 0 when it said none
    // (for "busy" also 0 when the wait is under half a minute: the form says "a few seconds"). A number of
    // ours, worked out from the account manager's seconds; nothing of the server's text
    Q_PROPERTY(int failureWaitMinutes READ failureWaitMinutes NOTIFY failureReasonChanged)

public:
    static void toggleAction();
    QString failureReason() const { return _failureReason; }
    int failureWaitMinutes() const { return _failureWaitMinutes; }
    // the account manager's reason (AccountManager::LoginFailure: 1 the name or password refused, 2 the server not
    // reached, 3 something else answered in its place, 4 the server's own error, 5 too many tries, 6 busy for a
    // moment); it comes just before its loginFailed
    void noteLoginFailure(int reason);

    LoginDialog(QQuickItem* parent = nullptr);

    ~LoginDialog();

    static void showWithSelection();

    // a sign-in page is on screen, however it came: the start's full-window one (LoginDialog.qml), the headset's
    // (OverlayLoginDialog.qml) or the one in the tablet from inside a world (dialogs/TabletLoginDialog.qml); each makes
    // one of these. Loaded but not shown doesn't count: hidden with its window (the desktop's tablet window toggled
    // off), or on the headset's tablet put away (which also sends that tablet Home, see the constructor). Its links
    // (Create an Account, Can't access your account?) open the web browser. Main thread
    static bool isShown();

signals:
    void handleLoginCompleted();
    void handleLoginFailed();
    void failureReasonChanged();

    // occurs upon dismissing the encouraging log in.
    void dismissedLoginDialog();

    void focusEnabled();
    void focusDisabled();

protected slots:
    Q_INVOKABLE void dismissLoginDialog();

    Q_INVOKABLE void login(const QString& username, const QString& password) const;

    Q_INVOKABLE bool getLoginDialogPoppedUp() const;
    // "Continue as": the saved sign-in already came back good from the metaverse since this start (SignInGate)
    Q_INVOKABLE bool savedSignInAccepted() const;

private:
    QString _failureReason;
    int _failureWaitMinutes { 0 };

    static QSet<LoginDialog*> _instances;   // the live ones (made and destroyed on the main thread, with their QML)
};

#endif // hifi_LoginDialog_h
