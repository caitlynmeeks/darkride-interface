//
//  LoginDialog.cpp
//  interface/src/ui
//
//  Created by Bradley Austin Davis on 2015/04/14
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "LoginDialog.h"

#include <ui/TabletScriptingInterface.h>

#include "AccountManager.h"
#include "DependencyManager.h"
#include "Menu.h"

#include "Application.h"
#include "scripting/HMDScriptingInterface.h"

HIFI_QML_DEF(LoginDialog)

static const QUrl TABLET_LOGIN_DIALOG_URL("dialogs/TabletLoginDialog.qml");
const QUrl LOGIN_DIALOG = PathUtils::qmlUrl("OverlayLoginDialog.qml");

static const QString SYSTEM_TABLET("com.highfidelity.interface.tablet.system");

QSet<LoginDialog*> LoginDialog::_instances;

LoginDialog::LoginDialog(QQuickItem *parent) : OffscreenQmlDialog(parent) {
    _instances.insert(this);

    // the headset's tablet put away with the sign-in page on it goes Home: nothing of it is left to type into unseen,
    // and isShown() can then trust the tablet's own shown flag, which scripts set (a flag set wrongly only closes
    // the page). Not the desktop's tablet window: its page goes with the window
    static bool tabletHooked = false;
    if (!tabletHooked) {
        tabletHooked = true;
        auto tablets = DependencyManager::get<TabletScriptingInterface>();
        auto tablet = dynamic_cast<TabletProxy*>(tablets->getTablet(SYSTEM_TABLET));
        if (tablet) {
            connect(tablet, &TabletProxy::tabletShownChanged, qApp, [tablet] {
                if (qApp->isHMDMode() && !tablet->property("tabletShown").toBool() &&
                        tablet->isPathLoaded(TABLET_LOGIN_DIALOG_URL)) {
                    tablet->gotoHomeScreen();
                }
            });
        }
    }
    auto accountManager = DependencyManager::get<AccountManager>();
    // the login hasn't been dismissed yet if the user isn't logged in and is encouraged to login.
#if !defined(Q_OS_ANDROID)
    connect(accountManager.data(), &AccountManager::loginComplete,
        this, &LoginDialog::handleLoginCompleted);
    // (#168) the reason first: the account manager says why just before each loginFailed, on the same thread
    connect(accountManager.data(), &AccountManager::loginFailedBecause, this, &LoginDialog::noteLoginFailure);
    connect(accountManager.data(), &AccountManager::loginFailed,
            this, &LoginDialog::handleLoginFailed);
    auto& signInGate = qApp->getSignInGate();
    connect(&signInGate, &SignInGate::loginDialogFocusEnabled, this, &LoginDialog::focusEnabled);
    connect(&signInGate, &SignInGate::loginDialogFocusDisabled, this, &LoginDialog::focusDisabled);
    connect(this, &LoginDialog::dismissedLoginDialog, &signInGate, &SignInGate::onDismissedLoginDialog);
#endif
}

LoginDialog::~LoginDialog() {
    _instances.remove(this);
}

bool LoginDialog::isShown() {
    if (_instances.isEmpty()) {
        return false;
    }
    auto tablets = DependencyManager::get<TabletScriptingInterface>();
    auto tablet = dynamic_cast<TabletProxy*>(tablets->getTablet(SYSTEM_TABLET));
    QQuickItem* tabletRoot = tablet ? tablet->getTabletRoot() : nullptr;
    bool tabletShown = tablet && tablet->property("tabletShown").toBool();
    for (LoginDialog* dialog : _instances) {
        // effective visibility: hidden with any window it sits in (the desktop's tablet window too)
        if (!dialog->isVisible()) {
            continue;
        }
        // the headset's tablet draws its page on a surface of its own, visible to Qt while the tablet is put away.
        // Headset only: on the desktop isVisible() tells the truth, and only the headset has the Home-on-hide net
        if (qApp->isHMDMode() && tabletRoot && tabletRoot->isAncestorOf(dialog) && !tabletShown) {
            continue;
        }
        return true;
    }
    return false;
}

void LoginDialog::showWithSelection() {
    auto tabletScriptingInterface = DependencyManager::get<TabletScriptingInterface>();
    auto tablet = dynamic_cast<TabletProxy*>(tabletScriptingInterface->getTablet(SYSTEM_TABLET));
    auto hmd = DependencyManager::get<HMDScriptingInterface>();

    if (!qApp->isHMDMode()) {
        if (qApp->getLoginDialogPoppedUp()) {
            LoginDialog::show();
            return;
        } else {
            if (!tablet->isPathLoaded(TABLET_LOGIN_DIALOG_URL)) {
                tablet->loadQMLSource(TABLET_LOGIN_DIALOG_URL);
            }
        }
    } else {
        if (!qApp->getLoginDialogPoppedUp()) {
            tablet->initialScreen(TABLET_LOGIN_DIALOG_URL);
        } else {
            qApp->getSignInGate().createLoginDialog();
        }
    }

    if (!hmd->getShouldShowTablet()) {
        hmd->openTablet();
    }
}

void LoginDialog::toggleAction() {
    auto accountManager = DependencyManager::get<AccountManager>();
    QAction* loginAction = Menu::getInstance()->getActionForOption(MenuOption::Login);
    if (loginAction == nullptr) return;

    static QMetaObject::Connection connection;
    if (connection) {
        disconnect(connection);
    }

    if (accountManager->isLoggedIn()) {
        // change the menu item to logout
        // the row's words only (mary's voice guide: sign in, never log in); its name for scripts, MenuOption::Login, stays
        loginAction->setText("Sign Out (" + accountManager->getAccountInfo().getUsername() + ")");
        connection = connect(loginAction, &QAction::triggered, accountManager.data(), &AccountManager::logout);
    } else {
        // change the menu item to login
        loginAction->setText(QString::fromUtf8("Sign In or Sign Up\u2026"));
        connection = connect(loginAction, &QAction::triggered, [] {
            // if not in login state, show.
            if (!qApp->getLoginDialogPoppedUp()) {
                LoginDialog::showWithSelection();
            }
        });
    }
}

void LoginDialog::dismissLoginDialog() {
    QAction* loginAction = Menu::getInstance()->getActionForOption(MenuOption::Login);
    if (loginAction == nullptr) return;

    loginAction->setEnabled(true);

    emit dismissedLoginDialog();
}

void LoginDialog::noteLoginFailure(int reason) {
    static const char* const NAMES[] = { "", "refused", "cantReach", "notDarkride", "serverTrouble", "tooManyTries",
                                         "busy" };
    const int TOO_MANY_TRIES = 5;
    const int BUSY = 6;
    const QString name = reason >= 1 && reason <= BUSY ? QString::fromLatin1(NAMES[reason]) : QString();
    // the wait asked with "too many tries", as the website words it: up to a minute is "a minute" (1), longer is
    // whole minutes rounded up; 0 when the server said none. With "busy" a wait under half a minute (or none said)
    // is 0, which the form words as "a few seconds". The account manager sets its seconds before this signal
    int minutes = 0;
    if (reason == TOO_MANY_TRIES || reason == BUSY) {
        const int SECONDS_PER_MINUTE = 60;
        const int MAX_WAIT_MINUTES = 15;
        const int BUSY_FEW_SECONDS_BELOW = 30;
        const int seconds = DependencyManager::get<AccountManager>()->loginRetryAfterSeconds();
        if (seconds > 0 && !(reason == BUSY && seconds < BUSY_FEW_SECONDS_BELOW)) {
            minutes = qBound(1, (seconds + SECONDS_PER_MINUTE - 1) / SECONDS_PER_MINUTE, MAX_WAIT_MINUTES);
        }
    }
    if (name != _failureReason || minutes != _failureWaitMinutes) {
        _failureReason = name;
        _failureWaitMinutes = minutes;
        emit failureReasonChanged();
    }
}

void LoginDialog::login(const QString& username, const QString& password) const {
    // the name typed can be an email address, and logs get shared: it stays out of the log
    qDebug() << "Attempting to login";
    DependencyManager::get<AccountManager>()->requestAccessToken(username, password);
}

bool LoginDialog::getLoginDialogPoppedUp() const {
    return qApp->getLoginDialogPoppedUp();
}

bool LoginDialog::savedSignInAccepted() const {
    return qApp->getSignInGate().savedSignInAccepted();
}
