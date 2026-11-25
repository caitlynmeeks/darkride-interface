//
//  QmlDock.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "QmlDock.h"

#include <algorithm>

#include <QtCore/QCoreApplication>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlContext>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtGui/QKeyEvent>
#include <QtGui/QSurfaceFormat>
#include <QtQuick/QQuickView>
#else
#include <QtQuickWidgets/QQuickWidget>
#endif
#include <QtCore/QSet>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractButton>

#include <gl/GLHelpers.h>
#include <OffscreenUi.h>

#include "DockTitleBar.h"
#include "InterfaceLogging.h"

// the card in place of a panel whose graphics couldn't start: Qt 6's view, in a build with the Vulkan setting
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && DARKRIDE_VULKAN_SETTING
#define DOCK_COULD_NOT_START_CARD 1
#include <QtCore/QVariantMap>
#include <QtGui/QColor>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include <DependencyManager.h>
#include <gpu/BackendChoice.h>

#include <QtCore/QTimer>

#include "Application.h"
#include "graphics/VulkanSetting.h"
#include "PanelTheme.h"
#include "VulkanNoticeText.h"

namespace {

// The colour of one of the panels' roles as the QML panels have it (panel/Theme.qml's palette): the skin's, else the
// chosen theme file's, else the built-in scheme's. Only the three roles the card uses.
QString roleColor(const QString& role) {
    static const QHash<QString, QHash<QString, QString>> BUILT_IN {
        { "graphite", { { "background", "#1c1c1f" }, { "text", "#ececf0" }, { "secondaryText", "#a1a1a9" } } },
        { "midnight", { { "background", "#000000" }, { "text", "#ffffff" }, { "secondaryText", "#99ebebf5" } } },
        { "dusk", { { "background", "#1b1828" }, { "text", "#eeeaf7" }, { "secondaryText", "#a9a3bf" } } },
        { "daylight", { { "background", "#f2f2f7" }, { "text", "#1c1c1e" }, { "secondaryText", "#6c6c70" } } },
    };
    auto theme = DependencyManager::get<PanelTheme>();
    QString scheme = theme ? theme->getScheme() : QString();
    if (theme) {
        const QColor skins(theme->getSkin().value("colors").toMap().value(role).toString());
        if (skins.isValid()) {
            return skins.name(QColor::HexArgb);
        }
        if (scheme == "custom") {
            const QVariantMap custom = theme->getCustom();
            const QColor customs(custom.value(role).toString());   // a theme file's colours are its own keys
            if (customs.isValid()) {
                return customs.name(QColor::HexArgb);
            }
            scheme = custom.value("base").toString();
        }
    }
    const auto found = BUILT_IN.constFind(scheme);
    return (found != BUILT_IN.constEnd() ? *found : BUILT_IN["graphite"]).value(role);
}

// Two sentences, centred, no mark, no button (the panels' empty state without its symbol): the title at the panels'
// body size and strong weight, the line at their detail size (11.5, drawn at 12: a sheet takes whole pixels, and it
// is the sentence people need) in the secondary colour. Real text in the app's font,
// which is the skin's when a skin sets one.
class CouldNotStartCard : public QWidget {
public:
    explicit CouldNotStartCard(QWidget* parent) : QWidget(parent) {
        setObjectName("DockCouldNotStartCard");
        setAttribute(Qt::WA_StyledBackground);   // a plain QWidget draws its sheet's background only with this
        setMinimumSize(320, 240);                // as the panel it stands for
        _title = new QLabel(vulkannotice::panelCardTitle(), this);
        _title->setObjectName("title");
        _line = new QLabel(vulkannotice::panelCardLine(), this);
        _line->setObjectName("line");
        for (QLabel* label : { _title, _line }) {
            label->setTextFormat(Qt::PlainText);
            label->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
            label->setWordWrap(true);
        }
        // the words keep to a column of TEXT_MAX_WIDTH at most, centred in the dock (mary: the line on two lines,
        // not one thin strip across a wide dock); its width is set as the card's changes (resizeEvent)
        _column = new QWidget(this);
        auto words = new QVBoxLayout(_column);
        words->setContentsMargins(0, 0, 0, 0);
        words->setSpacing(6);
        words->addWidget(_title);
        words->addWidget(_line);
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(MARGIN, MARGIN, MARGIN, MARGIN);
        layout->addStretch(1);
        layout->addWidget(_column, 0, Qt::AlignHCenter);
        layout->addStretch(1);
        fitColumn();
        updateLook();
        if (auto theme = DependencyManager::get<PanelTheme>()) {
            connect(theme.data(), &PanelTheme::changed, this, &CouldNotStartCard::updateLook);
        }
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        fitColumn();
    }

    // Once the card has stood 2 s on screen, the app's notices are told (they say the corner's line once a session,
    // for a dock and a world's panel together). A card hidden again within the 2 s tells nothing until it next shows.
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        if (_told || _waiting) {
            return;
        }
        _waiting = true;
        QTimer::singleShot(STOOD_MS, this, [this]() {
            _waiting = false;
            if (!_told && isVisible()) {
                _told = true;
                graphics::vulkanNotices()->notePanelCouldNotStart(graphics::VulkanNotices::PanelKind::DockedPanel);
            }
        });
    }

private:
    static const int STOOD_MS = 2000;
    static const int MARGIN = 24;
    static const int TEXT_MAX_WIDTH = 300;

    void fitColumn() {
        _column->setFixedWidth(qBound(1, width() - 2 * MARGIN, TEXT_MAX_WIDTH));
    }

    void updateLook() {
        // by its own name, so Build mode's sheet on the main window and the skin's don't colour it otherwise
        setStyleSheet(QStringLiteral(
            "QWidget#DockCouldNotStartCard { background: %1; }\n"
            "QWidget#DockCouldNotStartCard QLabel { background: transparent; }\n"
            "QWidget#DockCouldNotStartCard QLabel#title { color: %2; font-size: 14px; font-weight: 600; }\n"
            "QWidget#DockCouldNotStartCard QLabel#line { color: %3; font-size: 12px; }\n")
            .arg(roleColor("background"), roleColor("text"), roleColor("secondaryText")));
    }

    QLabel* _title { nullptr };
    QLabel* _line { nullptr };
    QWidget* _column { nullptr };
    bool _told { false };
    bool _waiting { false };
};

}   // namespace
#endif

// Return, Enter and "/" never leave a panel, whatever has its keyboard (a text field, a button, a row or nothing): in the 3D
// view they open Local Chat (ui/ChatButton.cpp), and a text field doesn't take the Return that finishes it (Qt's design, so a
// dialog hears it too), so that Return went on to the controls and chat opened, taking the keyboard from the field (Caity's
// Avatar search, 11-08). Held back the way chat looks for them: with Shift too ("/" on a Spanish keyboard), not with Control,
// Option or Command (Option-Return is full screen, from a panel too).
static bool staysInPanel(const QKeyEvent* event) {
    if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
        return false;
    }
    const int key = event->key();
    return key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Slash;
}

// The keys a panel's page took, and the ones that stay in a panel (staysInPanel), taken here. The page sees every release as
// ever; what stops is the send onward, for a key whose press it took, as that press never went on either. Only a fresh press
// counts: a repeat can belong to a key held before the page had the keyboard, and the controls are waiting for that key's
// release. Each fresh press sets or clears its key, so a press that went on always has its release go on too. A key stays
// taken through its repeats' releases (X11 sends them in pairs).
class PageKeys {
public:
    void pressed(QKeyEvent* event) {
        if (staysInPanel(event)) {
            event->accept();
        }
        if (event->isAutoRepeat()) {
            return;
        }
        if (event->isAccepted()) {
            _taken.insert(event->key());
        } else {
            _taken.remove(event->key());
        }
    }
    bool isTakenRelease(const QKeyEvent* event) {
        const bool taken = _taken.contains(event->key());
        if (!event->isAutoRepeat()) {
            _taken.remove(event->key());
        }
        return taken;
    }
    void clear() { _taken.clear(); }

private:
    QSet<int> _taken;
};

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// The panel's window on Qt 6. A window's keys don't climb to its container as a widget's do, so a key the page didn't
// take goes on to the controls from here, as QmlDock::event sends a QQuickWidget's on Qt 5 (push to talk's T, walking).
class DockQuickView : public QQuickView {
public:
    explicit DockQuickView(QQmlEngine* engine) : QQuickView(engine, nullptr) {}

protected:
    void keyPressEvent(QKeyEvent* event) override {
        QQuickView::keyPressEvent(event);
        _pageKeys.pressed(event);
        if (!event->isAccepted() && QCoreApplication::sendEvent(QCoreApplication::instance(), event)) {
            event->accept();
        }
    }
    void keyReleaseEvent(QKeyEvent* event) override {
        QQuickView::keyReleaseEvent(event);
        if (_pageKeys.isTakenRelease(event)) {
            event->accept();
            return;
        }
        if (!event->isAccepted() && QCoreApplication::sendEvent(QCoreApplication::instance(), event)) {
            event->accept();
        }
    }
    void focusOutEvent(QFocusEvent* event) override {
        QQuickView::focusOutEvent(event);
        _pageKeys.clear();
    }

private:
    PageKeys _pageKeys;
};
#else
// The panel's widget on Qt 5: a key the page didn't take climbs to QmlDock::event by itself.
class DockQuickWidget : public QQuickWidget {
public:
    DockQuickWidget(QQmlEngine* engine, QWidget* parent) : QQuickWidget(engine, parent) {}

protected:
    void keyPressEvent(QKeyEvent* event) override {
        QQuickWidget::keyPressEvent(event);
        _pageKeys.pressed(event);
    }
    void keyReleaseEvent(QKeyEvent* event) override {
        QQuickWidget::keyReleaseEvent(event);
        if (_pageKeys.isTakenRelease(event)) {
            event->accept();
        }
    }
    void focusOutEvent(QFocusEvent* event) override {
        QQuickWidget::focusOutEvent(event);
        _pageKeys.clear();
    }

private:
    PageKeys _pageKeys;
};
#endif

QmlDock::QmlDock(const QString& name, const QUrl& source, QWidget* parent) :
    QDockWidget(name, parent), _name(name), _source(source) {
    setObjectName(name + "Dock");
    // the bottom too, where My Files docks, so they tab with it (Caity, 10-27)
    setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea | Qt::BottomDockWidgetArea);
    setFeatures(DockWidgetClosable | DockWidgetMovable | DockWidgetFloatable);
    setTitleBarWidget(new DockTitleBar(this));
    for (auto button : findChildren<QAbstractButton*>()) {
        button->installEventFilter(this);
    }
    // its QML made the first time it shows (a drag, the saved layout, or Panels), and hidden with it
    connect(this, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) {
            makeContent();
        }
        // a page on the VR screen isn't the dock's to show or hide
        if (QQuickItem* page = _away ? nullptr : panel()) {
            page->setVisible(visible);
        }
    });
    connect(this, &QDockWidget::topLevelChanged, this, [this](bool floating) {
        qCDebug(interfaceapp) << objectName() << (floating ? "floating" : "docked");
    });
}

// Made before the dock's own window exists: a panel first opened floating (never docked) showed a blank square until
// it was docked once (Caity's friends test, 10-28, the Avatar panel). Its QML view, made only after the window was on
// screen, was the window's first OpenGL widget, and Qt then destroys and recreates the window, which on macOS (a tool
// window) came back empty. Made first, the window is created for it.
void QmlDock::setVisible(bool visible) {
    if (visible) {
        makeContent();
    }
    QDockWidget::setVisible(visible);
}

void QmlDock::setContextObject(const QString& name, QObject* object) {
    _contextObjects.append({ name, object });
}

void QmlDock::makeContent() {
    if (_view || _card) {
        return;   // made already, or its graphics couldn't start in this session: the card stays
    }
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    QQmlContext* desktop = offscreenUi ? offscreenUi->getSurfaceContext() : nullptr;
    if (!desktop) {
        qCWarning(interfaceapp) << objectName() << "has no QML engine to make its panel in";
        return;
    }
    gl::ViewChangeGuard guard;
    QQmlEngine* engine = desktop->engine();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    _view = new DockQuickView(engine);   // on the basic render loop: main.cpp
    QSurfaceFormat format = getDefaultOpenGLSurfaceFormat();
    format.setSwapInterval(0);   // a swap on the main thread must never wait for the display
    _view->setFormat(format);
    _view->setResizeMode(QQuickView::SizeRootObjectToView);
    _view->setColor(Qt::black);   // what shows before the page's first frame, instead of white
#ifdef DOCK_COULD_NOT_START_CARD
    // Only in a run whose world draws with Vulkan (the record's display plugins are that backend's: emptied when
    // the start fell back to OpenGL), where the card's words are true. Queued: Qt says it from inside the window's
    // first drawing, and the card takes the view away.
    if (gpu::backendChoice().makeDisplayPlugins) {
        connect(_view, &QQuickWindow::sceneGraphError, this, [this](QQuickWindow::SceneGraphError, const QString&) {
            QMetaObject::invokeMethod(this, [this]() { showCouldNotStartCard(); }, Qt::QueuedConnection);
        });
    }
#endif
#else
    _view = new DockQuickWidget(engine, this);
    _view->setResizeMode(QQuickWidget::SizeRootObjectToView);
    _view->setMinimumSize(320, 240);
#endif
    // the names the overlay panels find are the desktop's: the panel is made in a context under it
    auto context = new QQmlContext(desktop, _view);
    for (const auto& named : _contextObjects) {
        context->setContextProperty(named.first, named.second.data());
    }
    // the page's own panel, so it can close itself as its close box does (Page.qml closePanel: Explore after a Hop)
    context->setContextProperty("dockPanelName", _name);
    auto component = new QQmlComponent(engine, _source, QQmlComponent::PreferSynchronous, _view);
    QObject* object = component->isReady() ? component->create(context) : nullptr;
    if (!object) {
        qCWarning(interfaceapp) << objectName() << "couldn't make" << _source << component->errorString();
        return;
    }
    _view->setContent(_source, component, object);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    _container = QWidget::createWindowContainer(_view, this);
    _container->setMinimumSize(320, 240);
    _container->setFocusPolicy(Qt::StrongFocus);
    setWidget(_container);
#else
    setWidget(_view);
#endif
    qCDebug(interfaceapp) << objectName() << "made," << (isFloating() ? "floating" : "docked");
    emit contentMade();
}

// The panel's graphics couldn't start (see QmlDock.h): the page and its view go, as at quit, and the card stands in
// the dock for the rest of the session. One fixed line for the log: no panel's name, no address, nothing of a world.
void QmlDock::showCouldNotStartCard() {
#ifdef DOCK_COULD_NOT_START_CARD
    // It arrives queued, so it can land late: nothing is made once the app is closing, or once the view that failed
    // has gone already (the panels' QML is let go at quit, Panels::releaseQml).
    if (_card || !_view || qApp->isShutdownBegun()) {
        return;
    }
    qCDebug(interfaceapp) << "Vulkan notice: a docked panel's graphics could not start: a card is shown in its place";
    if (_away) {
        _away = false;   // its page goes with the view, out of the VR screen's slot
    }
    releaseContent();
    gl::ViewChangeGuard guard;
    _card = new CouldNotStartCard(this);
    setWidget(_card);
#endif
}

QWindow* QmlDock::contentWindow() const {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return _view;
#else
    return nullptr;
#endif
}

QQuickItem* QmlDock::makePage() {
    makeContent();
    return panel();
}

bool QmlDock::moveTo(QQuickItem* host) {
    QQuickItem* page = panel();
    if (!page || !host) {
        return false;
    }
    page->setPosition(QPointF(0, 0));
    page->setSize(host->size());
    page->setParentItem(host);   // a slot lays its pages out as they come in (ScreenSlot.qml's scale)
    page->setVisible(true);
    _away = true;
    return true;
}

bool QmlDock::moveBack(bool shown) {
    QQuickItem* page = panel();
    if (!page || !_view) {
        return false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    page->setParentItem(_view->contentItem());   // the view is the window here
#else
    page->setParentItem(_view->quickWindow()->contentItem());
#endif
    page->setPosition(QPointF(0, 0));
    page->setScale(1.0);
    if (page->metaObject()->indexOfProperty("screenScale") >= 0) {
        page->setProperty("screenScale", 1.0);
    }
    page->setSize(_view->size());
    page->setVisible(shown);
    _away = false;
    return true;
}

bool QmlDock::holdsWebView(const QQuickItem* item) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!item) {
        return false;
    }
    if (item->inherits("QQuickWebEngineView")) {
        return true;
    }
    const QList<QQuickItem*> children = item->childItems();
    return std::any_of(children.cbegin(), children.cend(), [](const QQuickItem* child) { return holdsWebView(child); });
#else
    Q_UNUSED(item);
    return false;   // Qt 5's web views move between windows (the VR screen's 11-01 runs)
#endif
}

void QmlDock::hideAway() {
    if (QQuickItem* page = _away ? panel() : nullptr) {
        page->setVisible(false);   // still in its slot; putting it on the screen again shows it (moveTo)
    }
}

void QmlDock::releaseAway() {
    if (!_away) {
        return;
    }
    _away = false;
    releaseContent();   // the view takes its page with it, out of the slot's window only as it goes
}

void QmlDock::setPageShown(bool shown) {
    if (QQuickItem* page = _away ? nullptr : panel()) {
        page->setVisible(shown);
    }
}

QQuickItem* QmlDock::panel() const {
    return _view ? _view->rootObject() : nullptr;
}

void QmlDock::releaseContent() {
    if (_card && !_view) {
        // at quit: the card goes too (it holds nothing of the QML engine's)
        gl::ViewChangeGuard guard;
        setWidget(nullptr);
        delete _card;
        return;
    }
    if (!_view) {
        return;
    }
    gl::ViewChangeGuard guard;
    setWidget(nullptr);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (_container) {
        delete _container;   // and the view it holds
        _container = nullptr;
    } else {
        delete _view;   // its panel failed to load, so it never went into a container
    }
#else
    delete _view;   // the page, its component and its context are the view's children
#endif
    _view = nullptr;
}

// a panel's own window coming or going beside the viewer's changes the GL view's surface on macOS: its float and close
// buttons, a double-click on its title and the end of a drag that docks it happen under the guard (as chat's)
bool QmlDock::event(QEvent* event) {
    switch (event->type()) {
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease:
        case QEvent::NonClientAreaMouseButtonDblClick:
        case QEvent::NonClientAreaMouseButtonRelease: {
            gl::ViewChangeGuard guard(event->type());
            return QDockWidget::event(event);
        }
        // closed, not only hidden (Build mode's layout, a re-dock and a tab behind another only hide it): a panel that
        // keeps something on while hidden learns of it by its panelClosed() (the radio's music, Caity's hand test 10-31)
        case QEvent::Close: {
            gl::ViewChangeGuard guard(event->type());
            const bool handled = QDockWidget::event(event);
            QQuickItem* item = panel();
            if (event->isAccepted() && item && item->metaObject()->indexOfMethod("panelClosed()") >= 0) {
                QMetaObject::invokeMethod(item, "panelClosed");
            }
            return handled;
        }
        // a key the page didn't take (a text field keeps what's typed) comes up to the panel: on to the controls, as the
        // 3D view's keys go (gl/GLWidget.cpp), so push to talk's T and walking work while a panel has the keyboard
        // (Caity's hand test 10-28: Push to talk switched on in Settings, then T did nothing)
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
            if (QCoreApplication::sendEvent(QCoreApplication::instance(), event)) {
                event->accept();
                return true;
            }
            return QDockWidget::event(event);
        default:
            return QDockWidget::event(event);
    }
}

bool QmlDock::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonRelease && !_releasing) {
        gl::ViewChangeGuard guard(event->type());
        _releasing = true;
        QCoreApplication::sendEvent(watched, event);
        _releasing = false;
        return true;
    }
    return QDockWidget::eventFilter(watched, event);
}
