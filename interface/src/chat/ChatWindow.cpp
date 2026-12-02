//
//  ChatWindow.cpp
//  interface/src/chat
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ChatWindow.h"

#include <algorithm>
#include <cmath>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QLocale>
#include <QtCore/QMimeDatabase>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtGui/QDesktopServices>
#include <QtGui/QImageReader>
#include <QtGui/QKeyEvent>
#include <QtGui/QMovie>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QResizeEvent>
#include <QtGui/QScreen>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QTextCursor>
#include <QtGui/QTextFrame>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QGraphicsOpacityEffect>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollBar>
#include <QShortcut>  // QtWidgets on Qt 5, QtGui on Qt 6
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QTextBrowser>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <AccountManager.h>
#include <AddressManager.h>
#include <ChatService.h>
#include <FriendsService.h>
#include <SettingHandle.h>
#include <gl/GLHelpers.h>

#include "Application.h"
#include "ChatTabletPage.h"
#include "InterfaceLogging.h"
#include "WorldChat.h"
#include "MainWindow.h"
#include "ui/PanelTheme.h"
#include "ui/Panels.h"
#include "ui/Popup.h"

#if defined(Q_OS_MACOS)
#include <sys/xattr.h>
#endif

// the web chat's colours (darkride_chat client/src/style.css), from the Darkride website's; under a skin, the skin's
// own colours take their places (ChatWindow::applyColours, from COLOURS below)
static QColor COLOUR_SIDEBAR;
static QColor COLOUR_PAGE;
static QColor COLOUR_SURFACE;
static QColor COLOUR_SELECTION;
static QColor COLOUR_TEXT;
static QColor COLOUR_MUTED;
static QColor COLOUR_CYAN;
static QColor COLOUR_RED;
static QColor COLOUR_CHIP;        // a reaction
static QColor COLOUR_CHIP_MINE;   // a reaction of yours
static QColor COLOUR_RAIL;        // the darkest: who you are, menus, fields
static const QColor COLOUR_VIOLET("#a548ff");
static const QColor COLOUR_GREEN("#50fa7b");
// each colour's value in Darkride's own look, and the skin colour (PanelTheme::COLOR_KEYS) that replaces it
static const struct {
    QColor* colour;
    const char* own;
    const char* skin;
} COLOURS[] = {
    { &COLOUR_SIDEBAR, "#171b2d", "card" },        { &COLOUR_PAGE, "#1c2136", "background" },
    { &COLOUR_SURFACE, "#242a44", "fill" },        { &COLOUR_SELECTION, "#333a5a", "cardPressed" },
    { &COLOUR_TEXT, "#f4f6f8", "text" },           { &COLOUR_MUTED, "#9aa1bd", "secondaryText" },
    { &COLOUR_CYAN, "#00afff", "tint" },           { &COLOUR_RED, "#ff5555", "destructive" },
    { &COLOUR_CHIP, "#2b3150", "fill" },           { &COLOUR_CHIP_MINE, "#1d3a5f", "cardPressed" },
    { &COLOUR_RAIL, "#10142a", "card" },
};
// a person's or room's own colour behind its first letter, as the web chat picks it (avatar.ts)
static const char* AVATAR_COLOURS[] = { "#0090d6", "#8a3bdc", "#2f9e5b", "#d4692b", "#c43f82", "#23a39a" };

// messages from one person this close together share one name and picture, as in Discord
static const qint64 GROUP_GAP_MS = 7 * 60 * 1000;
// a click each in a message's menu, as in the web client (client/src/emoji.ts)
static const QStringList QUICK_REACTIONS { "\U0001F44D", "\u2764\uFE0F", "\U0001F602", "\U0001F62E", "\U0001F622", "\U0001F389" };
// the sidebar's first row, the Friends page
static const QString FRIENDS_ROW = "friends:";
// the list's "Local Chat" (WorldChat): no Matrix room has an id like it
static const QString WORLD_ROOM = "world:";
// a friend's lists again at most this often when the window comes forward
static const qint64 FRIENDS_FRESH_MS = 15 * 1000;
static const int FRIENDS_REFRESH_MS = 60 * 1000;
// timeline events this close together are drawn once (a busy or flooded room); and the most items a conversation
// shows, the chat library's own cap (TIMELINE_ITEMS_MAX), so scrolling up stops asking for older ones there
static const int RENDER_DELAY_MS = 50;
static const int TIMELINE_ITEMS_MAX = 500;
// a message's picture fits in this, as Discord's do in a narrower column (narrow: the chat panel docked beside the
// 3D view, one column at a time)
static const QSize PICTURE_MAX(400, 300);
static const QSize PICTURE_MAX_NARROW(220, 220);
static const QSize PICTURE_UNKNOWN(300, 200);
// the rooms' column; narrower than this and a readable conversation beside it, the chat shows one at a time
static const int SIDEBAR_WIDTH = 240;
static const int NARROW_WIDTH = 720;
// shorter than this, the message box grows to three lines at most
static const int SHORT_HEIGHT = 360;
// the chat panel floating, the first time: as big as the chat window was before it could dock
static const QSize FLOATING_SIZE(940, 640);
// a GIF bigger than this shows as its first frame from a thumbnail rather than playing
static const qint64 GIF_PLAY_MAX_BYTES = 12 * 1024 * 1024;
// a GIF plays only this big in pixels too (frames are decoded on the main thread); a picture bigger than the second
// isn't decoded here at all (its grey box still opens it in the system's viewer)
static const qint64 GIF_PLAY_MAX_PIXELS = 1000 * 1000;
static const qint64 PICTURE_MAX_PIXELS = 60 * 1000 * 1000;
static const int AVATAR_FETCH_SIZE = 96;

static Setting::Handle<QByteArray> chatWindowGeometry("chat/windowGeometry");

enum RoomRole {
    RoomIdRole = Qt::UserRole,
    RoomKindRole,       // header, friends, world, channel, dm, group, invite
    RoomUnreadRole,
    RoomNotificationsRole,
    RoomAvatarRole,     // a dm's or group's picture
    RoomSubtitleRole,   // "Invited", "3 Members"
    RoomServerRole,     // another Matrix server, marked as the second line in place of the subtitle:
                        // the DM's other person's, the invite's sender's, or the group's maker's
};

static QColor colourFor(const QString& seed) {
    quint32 n = 0;
    for (QChar c : seed) {
        n = n * 31 + c.unicode();
    }
    return QColor(AVATAR_COLOURS[n % (sizeof(AVATAR_COLOURS) / sizeof(AVATAR_COLOURS[0]))]);
}

static QString initialOf(const QString& name) {
    QString trimmed = name;
    if (trimmed.startsWith('@') || trimmed.startsWith('#')) {
        trimmed.remove(0, 1);
    }
    trimmed = trimmed.trimmed();
    return trimmed.isEmpty() ? QString("?") : trimmed.left(trimmed.at(0).isHighSurrogate() ? 2 : 1).toUpper();
}

static QImage friendsIcon(int size, qreal pixelRatio) {
    QImage image(QSize(size, size) * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(pixelRatio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(COLOUR_SURFACE);
    painter.drawEllipse(QRectF(0, 0, size, size));
    // a head and shoulders, and another behind
    auto person = [&](qreal x, qreal scale, const QColor& colour) {
        painter.setBrush(colour);
        qreal head = size * 0.2 * scale;
        painter.drawEllipse(QPointF(x, size * 0.4), head, head);
        painter.drawPie(QRectF(x - size * 0.3 * scale, size * 0.62, size * 0.6 * scale, size * 0.5 * scale), 0, 180 * 16);
    };
    person(size * 0.62, 0.8, COLOUR_MUTED);
    person(size * 0.42, 1.0, COLOUR_TEXT);
    return image;
}

// the map pin: mary's drawing on a 24 grid (LOCAL-CHAT-C.md), in a square `side` wide with its top left at `origin`
static void drawMapPin(QPainter& painter, const QPointF& origin, qreal side, const QColor& colour, qreal width) {
    const qreal unit = side / 24.0;
    auto at = [&](qreal x, qreal y) { return origin + QPointF(x * unit, y * unit); };
    QPainterPath pin;
    pin.moveTo(at(12, 21.2));
    pin.cubicTo(at(12, 21.2), at(5.4, 15), at(5.4, 10));
    pin.arcTo(QRectF(at(5.4, 3.4), at(18.6, 16.6)), 180, -180);
    pin.cubicTo(at(18.6, 15), at(12, 21.2), at(12, 21.2));
    pin.closeSubpath();
    QPen pen(colour, width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(pin);
    painter.drawEllipse(at(12, 10), 2.4 * unit, 2.4 * unit);
}

// Local Chat's picture: a map pin, here, the people around you (mary, 11-29: a globe reads as everyone, General's reach)
static QImage worldIcon(int size, qreal pixelRatio) {
    QImage image(QSize(size, size) * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(pixelRatio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(COLOUR_SURFACE);
    painter.drawEllipse(QRectF(0, 0, size, size));
    // the pin scaled into the circle's middle
    drawMapPin(painter, QPointF(size * 0.2, size * 0.2), size * 0.6, COLOUR_TEXT, std::max(1.0, size / 18.0));
    return image;
}

// Local Chat's pin in its header, as the tablet's (LOCAL-CHAT-C.md): the pin alone, no circle, in the header's quieter
// text colour
static QImage headerPinIcon(int size, qreal pixelRatio) {
    QImage image(QSize(size, size) * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(pixelRatio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // the stroke is 1.7 on the 24 grid (mary, 12-02)
    drawMapPin(painter, QPointF(0, 0), size, COLOUR_MUTED, size * 1.7 / 24.0);
    return image;
}

// One of Darkride's own channels that everyone may see: its box says its reach ("Message everyone on Darkride in
// #general") so General never looks like the people around you (mary, 11-29). Not for a channel only some may see
// (invite only: Staff or Moderators), nor for a channel of anyone else's space.
static bool everyoneOnDarkride(const QJsonObject& room) {
    QString space = room.value("space").toString();
    if (space.isEmpty() || room.value("dm").toBool() || room.value("invite_only").toBool()) {
        return false;
    }
    auto service = DependencyManager::get<ChatService>();
    if (!service) {
        return false;
    }
    // Darkride's own space on our own server: "#darkride:" + the server in this account's id, the full alias (a
    // space of that name on another server isn't ours; security, 11-29)
    QString userId = service->userId();
    int colon = userId.indexOf(':');
    if (colon < 0) {
        return false;
    }
    QString ours = "#darkride:" + userId.mid(colon + 1);
    for (const QJsonValue& value : service->spaces()) {
        QJsonObject entry = value.toObject();
        if (entry.value("id").toString() == space) {
            return entry.value("alias").toString() == ours;
        }
    }
    return false;
}

static QImage avatarImage(const QString& seed, const QString& name, int size, qreal pixelRatio) {
    QImage image(QSize(size, size) * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(pixelRatio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colourFor(seed));
    painter.drawEllipse(QRectF(0, 0, size, size));
    QFont font = painter.font();
    font.setPixelSize(qRound(size * 0.42));
    font.setWeight(QFont::Medium);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, initialOf(name));
    return image;
}

// the part of @name:server before the colon
static QString localpartOf(const QString& userId) {
    QString id = userId.startsWith('@') ? userId.mid(1) : userId;
    int colon = id.indexOf(':');
    return colon < 0 ? id : id.left(colon);
}

// times as the system writes them (11:47 AM, or 11:47)
static QString whenText(qint64 ms) {
    QDateTime when = QDateTime::fromMSecsSinceEpoch(ms);
    QDate today = QDate::currentDate();
    QLocale locale = QLocale::system();
    QString clock = locale.toString(when.time(), QLocale::ShortFormat);
    if (when.date() == today) {
        return "Today at " + clock;
    }
    if (when.date() == today.addDays(-1)) {
        return "Yesterday at " + clock;
    }
    return locale.toString(when.date(), QLocale::ShortFormat) + " " + clock;
}

static QString dayText(qint64 ms) {
    return QLocale::system().toString(QDateTime::fromMSecsSinceEpoch(ms).date(), "MMMM d, yyyy");
}

static QString sizeText(qint64 bytes) {
    if (bytes <= 0) {
        return QString();
    }
    return QLocale::system().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

// a picture cut round, filling the circle
static QImage roundImage(const QImage& image, int size, qreal pixelRatio) {
    QImage round(QSize(size, size) * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    round.setDevicePixelRatio(pixelRatio);
    round.fill(Qt::transparent);
    QPainter painter(&round);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath circle;
    circle.addEllipse(QRectF(0, 0, size, size));
    painter.setClipPath(circle);
    QSize filled = image.size().scaled(QSize(size, size), Qt::KeepAspectRatioByExpanding);
    painter.drawImage(QRectF((size - filled.width()) / 2.0, (size - filled.height()) / 2.0, filled.width(), filled.height()),
                      image);
    return round;
}

// a message's picture in its box, the corners rounded as Discord's
static QImage boxedImage(const QImage& image, const QSize& box, qreal pixelRatio) {
    QImage boxed(box * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    boxed.setDevicePixelRatio(pixelRatio);
    boxed.fill(Qt::transparent);
    QPainter painter(&boxed);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath corners;
    corners.addRoundedRect(QRectF(0, 0, box.width(), box.height()), 6, 6);
    painter.setClipPath(corners);
    if (image.isNull()) {
        painter.fillPath(corners, COLOUR_SURFACE);
    } else {
        QSize fitted = image.size().scaled(box, Qt::KeepAspectRatio);
        painter.drawImage(QRectF((box.width() - fitted.width()) / 2.0, (box.height() - fitted.height()) / 2.0,
                                 fitted.width(), fitted.height()),
                          image);
    }
    return boxed;
}

// a picture's size in the conversation: its own, made to fit max, never enlarged (PICTURE_UNKNOWN, made to fit, when
// its message didn't say)
static QSize pictureBox(QSize size, const QSize& max) {
    if (size.width() <= 0 || size.height() <= 0) {
        size = PICTURE_UNKNOWN;
    }
    if (size.width() > max.width() || size.height() > max.height()) {
        size.scale(max, Qt::KeepAspectRatio);
    }
    return size.expandedTo(QSize(16, 16));
}

// a name from a message (the sender's) as a file's name: letters, digits, spaces, dashes and underscores only (so no
// path, no ".." and no leading dot), not one of Windows' device names, at most 80 characters; its extension left off
static QString safeBaseName(const QString& name) {
    QString base = QFileInfo(name).completeBaseName();
    base.replace(QRegularExpression(R"([^\p{L}\p{N} _\-]+)"), "_");
    base = base.trimmed().left(80);
    static const QRegularExpression DEVICE("^(con|prn|aux|nul|com[1-9]|lpt[1-9])$", QRegularExpression::CaseInsensitiveOption);
    if (DEVICE.match(base).hasMatch()) {
        base = "file-" + base;
    }
    return base.isEmpty() ? QString("download") : base;
}

// a file written from chat, marked as downloaded from the internet as browsers mark theirs, so the system asks before
// running it (Gatekeeper on macOS, SmartScreen on Windows)
static void markDownloaded(const QString& path) {
#if defined(Q_OS_MACOS)
    QByteArray value = QString("0083;%1;Darkride;").arg(QDateTime::currentSecsSinceEpoch(), 8, 16, QChar('0')).toUtf8();
    setxattr(QFile::encodeName(path).constData(), "com.apple.quarantine", value.constData(), value.size(), 0, 0);
#elif defined(Q_OS_WIN)
    QFile zone(path + ":Zone.Identifier");
    if (zone.open(QIODevice::WriteOnly)) {
        zone.write("[ZoneTransfer]\r\nZoneId=3\r\n");
    }
#else
    Q_UNUSED(path);
#endif
}

static QString compactJson(const QJsonValue& value) {
    if (value.isObject()) {
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    }
    return value.toString();
}

// plain text as rich text: escaped, web addresses and Darkride's place links (hifi://, as Explore's Copy Link gives)
// made links, line breaks kept
static QString richBody(const QString& body) {
    static const QRegularExpression url(R"(((?:https?|hifi)://[^\s<]*[^\s<.,;:!?)\]'"]))");
    QString html = body.toHtmlEscaped();
    html.replace(url, "<a href=\"\\1\">\\1</a>");
    return html;
}

// --- people on other Matrix servers ----------------------------------------------------------------------------------
// Anyone on Matrix can message a Darkride account from their own server under any name they choose. Wherever one
// appears, their server shows beside the name as the web chat draws it (style.css .server-tag): an amber box with a
// globe. It is always drawn (a picture in the conversation, painted in the room list, a picture in a label), never
// text in the name's run, so no display name can make one. In plain text (a menu, a tooltip) they read
// "Name · their.server". ChatService::serverElsewhere says who is elsewhere.

static const QColor COLOUR_ELSEWHERE("#f0b232");
static const int SERVER_MARK_PADDING = 5;
static const int SERVER_MARK_GAP = 3;

// a long server name keeps its end, the part that says whose it is, as the web chat's does
static QString shownServer(const QString& server) {
    return server.size() > 32 ? QString::fromUtf8("\u2026") + server.right(31) : server;
}

static QFont serverMarkFont(int pixelSize) {
    QFont font = QApplication::font();
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::DemiBold);
    font.setCapitalization(QFont::MixedCase);
    return font;
}

static QSizeF serverMarkSize(const QString& text, int pixelSize) {
    qreal width = 2 * SERVER_MARK_PADDING + pixelSize + SERVER_MARK_GAP +
                  QFontMetricsF(serverMarkFont(pixelSize)).horizontalAdvance(text);
    return QSizeF(std::ceil(width), pixelSize + 7);
}

// the mark with its top left at a point; at most maxWidth wide when one is given (the server's start elided, so its
// end stays)
static void paintServerMark(QPainter* painter, const QPointF& topLeft, const QString& server, int pixelSize,
                            qreal maxWidth = 0) {
    QString text = shownServer(server);
    QFont font = serverMarkFont(pixelSize);
    QSizeF size = serverMarkSize(text, pixelSize);
    if (maxWidth > 0 && size.width() > maxWidth) {
        qreal room = maxWidth - (size.width() - QFontMetricsF(font).horizontalAdvance(text));
        text = QFontMetricsF(font).elidedText(text, Qt::ElideLeft, std::max<qreal>(room, 0));
        size = serverMarkSize(text, pixelSize);
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QRectF box(topLeft, size);
    painter->setPen(QPen(QColor(240, 178, 50, 153), 1));
    painter->setBrush(QColor(240, 178, 50, 20));
    painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    // a globe: a circle, its meridian and its equator, as Local Chat's picture
    qreal globeSize = pixelSize - 1;
    QRectF globe(box.left() + SERVER_MARK_PADDING, box.center().y() - globeSize / 2, globeSize, globeSize);
    painter->setPen(QPen(COLOUR_ELSEWHERE, 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(globe);
    painter->drawEllipse(globe.adjusted(globeSize * 0.28, 0, -globeSize * 0.28, 0));
    painter->drawLine(QPointF(globe.left(), globe.center().y()), QPointF(globe.right(), globe.center().y()));
    painter->setFont(font);
    painter->drawText(QRectF(globe.right() + SERVER_MARK_GAP + 1, box.top(), box.right() - globe.right(), box.height()),
                      Qt::AlignLeft | Qt::AlignVCenter, text);
    painter->restore();
}

// the mark as a picture, for the conversation's document and for labels
static QImage serverMarkImage(const QString& server, int pixelSize, qreal pixelRatio) {
    QSize size = serverMarkSize(shownServer(server), pixelSize).toSize();
    QImage image(size * pixelRatio, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(pixelRatio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    paintServerMark(&painter, QPointF(0, 0), server, pixelSize);
    return image;
}

// a tooltip that always shows as the words given: Qt takes a tooltip that looks like markup for rich text, so a name
// from the network goes in escaped, inside markup of ours
static QString plainToolTip(const QString& text) {
    return "<p>" + text.toHtmlEscaped() + "</p>";
}

// a menu item's words as given: "&" would mark a keyboard shortcut
static QString menuText(QString text) {
    return text.replace('&', "&&");
}

// --- the room list: section headings, channels with "#", direct messages with the person's picture ----------------

class RoomDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QString kind = index.data(RoomKindRole).toString();
        return QSize(option.rect.width(), kind == "header" ? 34 : kind == "channel" ? 34 : 42);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        QString kind = index.data(RoomKindRole).toString();
        QString name = index.data(Qt::DisplayRole).toString();
        QRect rect = option.rect;
        QFont font = option.font;

        if (kind == "header") {
            font.setPixelSize(11);
            font.setWeight(QFont::DemiBold);
            font.setCapitalization(QFont::AllUppercase);
            painter->setFont(font);
            painter->setPen(COLOUR_MUTED);
            painter->drawText(rect.adjusted(16, 12, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, name);
            painter->restore();
            return;
        }

        int unread = index.data(RoomUnreadRole).toInt();
        int notifications = index.data(RoomNotificationsRole).toInt();
        bool selected = option.state & QStyle::State_Selected;
        bool hovered = option.state & QStyle::State_MouseOver;
        bool bright = selected || hovered || unread > 0 || kind == "invite";

        QRectF row = QRectF(rect).adjusted(8, 1, -8, -1);
        QPainterPath shape;
        shape.addRoundedRect(row, 4, 4);
        if (selected) {
            painter->fillPath(shape, COLOUR_SELECTION);
        } else if (kind == "invite") {
            painter->fillPath(shape, QColor(165, 72, 255, 31));
        } else if (hovered) {
            painter->fillPath(shape, QColor(255, 255, 255, 13));
        }
        // a channel with new messages: the small white pip at the left edge, as Discord marks it
        if (kind == "channel" && unread > 0 && !selected) {
            QPainterPath pip;
            pip.addRoundedRect(QRectF(rect.left(), rect.center().y() - 4, 4, 8), 2, 2);
            painter->fillPath(pip, COLOUR_TEXT);
        }

        int x = row.left() + 8;
        if (kind != "channel") {
            QImage picture = index.data(RoomAvatarRole).value<QImage>();
            int size = 28;
            painter->drawImage(QRectF(x, row.center().y() - size / 2.0, size, size), picture);
            x += size + 10;
        } else {
            QFont hash = font;
            hash.setPixelSize(20);
            painter->setFont(hash);
            painter->setPen(COLOUR_MUTED);
            painter->drawText(QRect(x, row.top(), 20, row.height()), Qt::AlignCenter, "#");
            x += 28;
        }

        // the count on the right: red for mentions and direct messages, as Discord's
        QString badge;
        // (on a selected row, a dark inset: the selection's own colour would hide it; mary 11-08)
        QColor badgeColour = selected ? COLOUR_RAIL : COLOUR_SELECTION;
        if (notifications > 0) {
            badge = QString::number(notifications);
            badgeColour = COLOUR_RED;
        } else if ((kind == "dm" || kind == "world") && unread > 0) {
            badge = QString::number(unread);
        }
        int right = row.right() - 8;
        if (!badge.isEmpty()) {
            QFont small = font;
            small.setPixelSize(12);
            small.setWeight(QFont::Bold);
            painter->setFont(small);
            int width = std::max(18, QFontMetrics(small).horizontalAdvance(badge) + 10);
            QRectF pill(right - width, row.center().y() - 9, width, 18);
            QPainterPath path;
            path.addRoundedRect(pill, 9, 9);
            painter->fillPath(path, badgeColour);
            painter->setPen(Qt::white);
            painter->drawText(pill, Qt::AlignCenter, badge);
            right -= width + 6;
        }

        font.setPixelSize(15);
        font.setWeight(unread > 0 ? QFont::Medium : QFont::Normal);
        painter->setFont(font);
        painter->setPen(bright ? COLOUR_TEXT : COLOUR_MUTED);
        QRect textRect(x, row.top(), right - x, row.height());
        QString subtitle = index.data(RoomSubtitleRole).toString();
        QString server = index.data(RoomServerRole).toString();
        if (!server.isEmpty()) {
            // someone on another server: their server is the second line, whole or cut at its start, so a long name
            // can't push it out of sight
            painter->drawText(textRect.adjusted(0, 0, 0, -14), Qt::AlignLeft | Qt::AlignVCenter,
                              QFontMetrics(font).elidedText(name, Qt::ElideRight, textRect.width()));
            paintServerMark(painter, QPointF(textRect.left(), row.top() + 20), server, 11, textRect.width());
        } else if (!subtitle.isEmpty()) {
            QFontMetrics metrics(font);
            painter->drawText(textRect.adjusted(0, 0, 0, -14), Qt::AlignLeft | Qt::AlignVCenter,
                              metrics.elidedText(name, Qt::ElideRight, textRect.width()));
            QFont sub = font;
            sub.setPixelSize(12);
            sub.setWeight(QFont::Normal);
            painter->setFont(sub);
            painter->setPen(COLOUR_MUTED);
            painter->drawText(textRect.adjusted(0, 18, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                              QFontMetrics(sub).elidedText(subtitle, Qt::ElideRight, textRect.width()));
        } else {
            painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                              QFontMetrics(font).elidedText(name, Qt::ElideRight, textRect.width()));
        }
        painter->restore();
    }
};

// --- the window ---------------------------------------------------------------------------------------------------

QPointer<ChatWindow> ChatWindow::_instance;
QPointer<QDockWidget> ChatWindow::_dock;

// The "Chat" dock panel. Its own window coming or going beside the viewer's changes the GL view's surface on macOS, so
// its float and close buttons, a double-click on its title and the end of a drag that docks it are handled under
// gl::ViewChangeGuard, as the main window's own layout changes are (Application::notify): opening chat crashed in
// Apple's GL driver as Build mode's panels had.
class ChatDock : public QDockWidget {
public:
    explicit ChatDock(QWidget* parent) : QDockWidget("Chat", parent) {
        setObjectName("ChatDock");
        // the bottom too, where My Files docks, so they tab with it (Caity, 10-27)
        setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea | Qt::BottomDockWidgetArea);
        setFeatures(DockWidgetClosable | DockWidgetMovable | DockWidgetFloatable);
        for (auto button : findChildren<QAbstractButton*>()) {
            button->installEventFilter(this);
        }
    }

protected:
    bool event(QEvent* event) override {
        switch (event->type()) {
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseButtonRelease:
            case QEvent::NonClientAreaMouseButtonDblClick:
            case QEvent::NonClientAreaMouseButtonRelease:
            case QEvent::Close: {
                gl::ViewChangeGuard guard(event->type());
                return QDockWidget::event(event);
            }
            default:
                return QDockWidget::event(event);
        }
    }

    // a title button acts on its release: delivered to it here, under the guard
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::MouseButtonRelease && !_releasing) {
            gl::ViewChangeGuard guard(event->type());
            _releasing = true;
            QCoreApplication::sendEvent(watched, event);
            _releasing = false;
            return true;
        }
        return QDockWidget::eventFilter(watched, event);
    }

    // where it floats, for the next start (the main window's saved layout, when it has one, places it after)
    void hideEvent(QHideEvent* event) override {
        if (isFloating()) {
            chatWindowGeometry.set(saveGeometry());
        }
        QDockWidget::hideEvent(event);
    }

private:
    bool _releasing { false };
};

// the chat panel floating at its first size in the middle of the main window, kept on the main window's screen (a main
// window near the screen's edge would have it hang off)
static void placeFloating(QDockWidget* panel, QWidget* window) {
    QRect screen = window->screen() ? window->screen()->availableGeometry() : QRect();
    QRect rect(QPoint(), screen.isValid() ? FLOATING_SIZE.boundedTo(screen.size()) : FLOATING_SIZE);
    rect.moveCenter(window->geometry().center());
    if (screen.isValid()) {
        rect.moveLeft(std::max(screen.left(), std::min(rect.left(), screen.right() + 1 - rect.width())));
        rect.moveTop(std::max(screen.top(), std::min(rect.top(), screen.bottom() + 1 - rect.height())));
    }
    panel->resize(rect.size());
    panel->move(rect.topLeft());
}

QDockWidget* ChatWindow::dock() {
    if (!_dock) {
        gl::ViewChangeGuard guard;
        MainWindow* window = qApp->getWindow();
        _dock = new ChatDock(window);
        // hidden before it joins the main window, so it never shows there by itself; floating, as chat was before
        _dock->hide();
        window->addDockWidget(Qt::RightDockWidgetArea, _dock);
        _dock->setFloating(true);
        QByteArray geometry = chatWindowGeometry.get();
        if (geometry.isEmpty() || !_dock->restoreGeometry(geometry)) {
            placeFloating(_dock, window);
        }
        // shown by the main window's saved layout, or a drag: the chat in it, made the first time
        connect(_dock.data(), &QDockWidget::visibilityChanged, _dock.data(), [](bool visible) {
            if (visible) {
                content();
            }
        });
        // for a crash report: whether chat was in the main window or its own when it happened
        connect(_dock.data(), &QDockWidget::topLevelChanged, _dock.data(), [](bool floating) {
            qCDebug(interfaceapp) << "chat panel" << (floating ? "floating" : "docked");
        });
    }
    return _dock;
}

void ChatWindow::resetDock() {
    gl::ViewChangeGuard guard;
    QDockWidget* panel = dock();
    panel->setFloating(true);
    placeFloating(panel, qApp->getWindow());
}

ChatWindow* ChatWindow::content() {
    if (!_instance) {
        gl::ViewChangeGuard guard;
        _instance = new ChatWindow(dock());
        _dock->setWidget(_instance);
        qCDebug(interfaceapp) << "chat panel made," << (_dock->isFloating() ? "floating" : "docked");
    }
    return _instance;
}

QKeySequence ChatWindow::shortcut() {
    return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D);
}

void ChatWindow::openWorld(bool command) {
    gl::ViewChangeGuard guard;
    QDockWidget* panel = dock();
    ChatWindow* chat = content();
    const bool inSight = panel->isVisible() && !panel->visibleRegion().isEmpty();
    panel->show();
    panel->raise();
    if (panel->isFloating()) {
        panel->activateWindow();
    }
    chat->_worldByKey = true;
    chat->_worldHideOnEsc = !inSight;
    chat->selectRoom(WORLD_ROOM);
    chat->showRooms(false);
    chat->_composer->setFocus();
    if (command && chat->_composer->isEnabled() && chat->_composer->toPlainText().isEmpty()) {
        chat->_composer->setPlainText("/");
        chat->_composer->moveCursor(QTextCursor::End);
    }
}

void ChatWindow::backToWorld(bool hide) {
    _worldByKey = false;
    // the box lets the keys go too, so a floating chat window keeps none of them
    _composer->clearFocus();
    if (hide && _worldHideOnEsc && _dock) {
        gl::ViewChangeGuard guard;
        _dock->hide();
    }
    _worldHideOnEsc = false;
    if (auto view = qApp->getPrimaryWidget()) {
        view->activateWindow();
        view->setFocus();
    }
}

void ChatWindow::toggle() {
    // a window coming or going beside the viewer's, or a panel in it, changes the GL view: no frame is drawn to it
    // meanwhile (gl::ViewChangeGuard; see ChatDock)
    gl::ViewChangeGuard guard;
    QDockWidget* panel = dock();
    ChatWindow* chat = content();
    // tabbed behind another panel, docked chat is still visible to Qt, only moved out of sight (QWidgetAnimator)
    const bool inSight = panel->isVisible() && !panel->visibleRegion().isEmpty();
    if (inSight && chat->isActiveWindow()) {
        panel->hide();
        return;
    }
    panel->show();
    // in front of the other windows when floating; docked among others as tabs, the tab in front
    panel->raise();
    if (panel->isFloating()) {
        panel->activateWindow();
    }
    // it opens on Local Chat, the conversation of the place you're in (Caity 11-08); brought to the front, it stays
    // where it was, and a problem with chat itself stays in sight (as updateState shows it)
    auto service = DependencyManager::get<ChatService>();
    if (!inSight && !(service && service->state() == ChatService::State::Unavailable)) {
        chat->selectRoom(WORLD_ROOM);
        chat->showRooms(false);
    }
    if (chat->_composer->isEnabled()) {
        chat->_composer->setFocus();
    }
}

ChatWindow::ChatWindow(QWidget* parent) : QWidget(parent) {
    setObjectName("DarkrideChat");
    setAttribute(Qt::WA_StyledBackground);
    // docked under Build mode's Inspector, on a laptop's height: the room's name, a little conversation, the message box
    setMinimumSize(300, 200);
    _pictureMax = PICTURE_MAX;
    applyColours();
    if (auto theme = DependencyManager::get<PanelTheme>()) {
        connect(theme.data(), &PanelTheme::changed, this, &ChatWindow::applyColours);
    }

    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // the left: Darkride's channels, then direct messages, then who you are
    auto sidebar = new QWidget(this);
    sidebar->setObjectName("ChatSidebar");
    sidebar->setAttribute(Qt::WA_StyledBackground);
    sidebar->setFixedWidth(SIDEBAR_WIDTH);
    _sidebar = sidebar;
    auto sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    sidebarLayout->setSpacing(0);
    _spaceTitle = new QLabel("Darkride", sidebar);
    _spaceTitle->setObjectName("ChatSidebarHead");
    _spaceTitle->setFixedHeight(48);
    _spaceTitle->setTextFormat(Qt::PlainText);
    sidebarLayout->addWidget(_spaceTitle);
    _roomList = new QListWidget(sidebar);
    _roomList->setObjectName("ChatRooms");
    _roomList->setItemDelegate(new RoomDelegate(_roomList));
    _roomList->setMouseTracking(true);
    _roomList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    _roomList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    sidebarLayout->addWidget(_roomList, 1);
    auto me = new QWidget(sidebar);
    me->setObjectName("ChatMe");
    me->setAttribute(Qt::WA_StyledBackground);
    me->setFixedHeight(52);
    auto meLayout = new QHBoxLayout(me);
    meLayout->setContentsMargins(8, 6, 8, 6);
    meLayout->setSpacing(8);
    _userAvatar = new QLabel(me);
    _userAvatar->setFixedSize(32, 32);
    meLayout->addWidget(_userAvatar);
    auto meText = new QVBoxLayout();
    meText->setSpacing(0);
    _userName = new QLabel(me);
    _userName->setTextFormat(Qt::PlainText);   // what the network says (names, room names, errors): never styled text
    _userName->setObjectName("ChatMeName");
    _userStatus = new QLabel(me);
    _userStatus->setTextFormat(Qt::PlainText);
    _userStatus->setObjectName("ChatMeStatus");
    meText->addWidget(_userName);
    meText->addWidget(_userStatus);
    meLayout->addLayout(meText, 1);
    sidebarLayout->addWidget(me);
    layout->addWidget(sidebar);
    _me = me;
    _me->setCursor(Qt::PointingHandCursor);
    _me->setToolTip("Who sees where you are");
    _me->installEventFilter(this);

    // the right: the room's name, then its conversation and the message box (or why there is none)
    auto main = new QWidget(this);
    _main = main;
    auto mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);
    auto roomHead = new QWidget(main);
    roomHead->setObjectName("ChatRoomHead");
    roomHead->setAttribute(Qt::WA_StyledBackground);
    roomHead->setFixedHeight(48);
    auto roomHeadLayout = new QHBoxLayout(roomHead);
    roomHeadLayout->setContentsMargins(0, 0, 0, 0);
    roomHeadLayout->setSpacing(0);
    _roomsButton = new QToolButton(roomHead);
    _roomsButton->setObjectName("ChatRoomsButton");
    _roomsButton->setText(QString::fromUtf8("\u2039"));   // ‹
    _roomsButton->setToolTip("Channels and direct messages");
    _roomsButton->setCursor(Qt::PointingHandCursor);
    _roomsButton->hide();
    roomHeadLayout->addWidget(_roomsButton);
    // Local Chat's map pin before its title, as in the list and on the tablet (LOCAL-CHAT-C.md); shown by updateRoomTopic
    _roomPin = new QLabel(roomHead);
    _roomPin->setObjectName("ChatRoomPin");
    _roomPin->hide();
    roomHeadLayout->addWidget(_roomPin);
    _roomTitle = new QLabel(roomHead);
    _roomTitle->setObjectName("ChatRoomTitle");
    _roomTitle->setTextFormat(Qt::PlainText);
    _roomTitle->installEventFilter(this);   // a direct message's title shows the person's card
    // a long name gives way (cut off) before the server's mark beside it does
    _roomTitle->setMinimumWidth(1);
    roomHeadLayout->addWidget(_roomTitle);
    // someone on another Matrix server (a direct message's other person, or a group's maker): their server, as a mark
    _roomServer = new QLabel(roomHead);
    _roomServer->hide();
    roomHeadLayout->addWidget(_roomServer);
    _roomTopic = new QLabel(roomHead);
    _roomTopic->setObjectName("ChatRoomTopic");
    _roomTopic->setTextFormat(Qt::PlainText);
    // 18 px tall, so the layout centres it on the title's line and Local Chat's thin line before it is a short divider,
    // not the header's full height (mary, 12-02)
    _roomTopic->setMaximumHeight(18);
    roomHeadLayout->addWidget(_roomTopic, 1);
    // Block or Unblock for a direct message's other person on another server (the Matrix ignore list)
    _roomBlock = new QPushButton(roomHead);
    _roomBlock->setObjectName("ChatRowButton");
    _roomBlock->setCursor(Qt::PointingHandCursor);
    _roomBlock->hide();
    roomHeadLayout->addWidget(_roomBlock);
    roomHeadLayout->addSpacing(12);
    connect(_roomBlock, &QPushButton::clicked, this, [this] {
        QJsonObject room = roomById(_room);
        QString other = room.value("dm").toBool() ? room.value("dm_user").toString() : QString();
        if (!other.isEmpty()) {
            blockElsewhere(other, room.value("name").toString());
        }
    });
    mainLayout->addWidget(roomHead);
    connect(_roomsButton, &QToolButton::clicked, this, [this] { showRooms(true); });
    _pages = new QStackedWidget(main);
    mainLayout->addWidget(_pages, 1);
    layout->addWidget(main, 1);

    // page 0: signing in, signed out, or chat unavailable
    auto statePage = new QWidget(_pages);
    auto stateLayout = new QVBoxLayout(statePage);
    stateLayout->addStretch(1);
    _stateText = new QLabel(statePage);
    _stateText->setTextFormat(Qt::PlainText);
    _stateText->setObjectName("ChatState");
    _stateText->setAlignment(Qt::AlignCenter);
    _stateText->setWordWrap(true);
    stateLayout->addWidget(_stateText);
    _retryButton = new QPushButton("Try Again", statePage);
    stateLayout->addWidget(_retryButton, 0, Qt::AlignHCenter);
    stateLayout->addStretch(1);
    _pages->addWidget(statePage);
    connect(_retryButton, &QPushButton::clicked, this, [] {
        if (auto service = DependencyManager::get<ChatService>()) {
            service->retry();
        }
    });

    // page 1: an invitation, with Join and Decline (and Block, from someone on another Matrix server: then the sentence
    // ends "from", their server's mark follows on its own line, and "another Matrix server, not Darkride." after it)
    auto invitePage = new QWidget(_pages);
    auto inviteLayout = new QVBoxLayout(invitePage);
    inviteLayout->addStretch(1);
    _inviteText = new QLabel(invitePage);
    _inviteText->setTextFormat(Qt::PlainText);
    _inviteText->setObjectName("ChatState");
    _inviteText->setAlignment(Qt::AlignCenter);
    _inviteText->setWordWrap(true);
    inviteLayout->addWidget(_inviteText);
    _inviteServer = new QLabel(invitePage);
    _inviteServer->setAlignment(Qt::AlignCenter);
    _inviteServer->hide();
    inviteLayout->addWidget(_inviteServer);
    _inviteNote = new QLabel("another Matrix server, not Darkride.", invitePage);
    _inviteNote->setTextFormat(Qt::PlainText);
    _inviteNote->setObjectName("ChatState");
    _inviteNote->setAlignment(Qt::AlignCenter);
    _inviteNote->hide();
    inviteLayout->addWidget(_inviteNote);
    auto inviteButtons = new QHBoxLayout();
    inviteButtons->addStretch(1);
    auto join = new QPushButton("Join", invitePage);
    auto decline = new QPushButton("Decline", invitePage);
    decline->setObjectName("ChatDecline");
    _inviteBlock = new QPushButton("Block", invitePage);
    _inviteBlock->setObjectName("ChatDecline");
    _inviteBlock->hide();
    inviteButtons->addWidget(join);
    inviteButtons->addWidget(decline);
    inviteButtons->addWidget(_inviteBlock);
    inviteButtons->addStretch(1);
    inviteLayout->addLayout(inviteButtons);
    inviteLayout->addStretch(1);
    _pages->addWidget(invitePage);
    connect(join, &QPushButton::clicked, this, [this] {
        if (auto service = DependencyManager::get<ChatService>()) {
            service->join(_room);
        }
    });
    connect(decline, &QPushButton::clicked, this, [this] {
        if (auto service = DependencyManager::get<ChatService>()) {
            service->leave(_room);
        }
    });
    // blocking them declines the invite too
    connect(_inviteBlock, &QPushButton::clicked, this, [this] {
        QJsonObject room = roomById(_room);
        QString inviter = room.value("inviter").toString();
        if (room.value("invited").toBool() && !inviter.isEmpty()) {
            blockElsewhere(inviter, inviterName(room), _room);
        }
    });

    // page 2: the conversation
    auto conversation = new QWidget(_pages);
    auto conversationLayout = new QVBoxLayout(conversation);
    conversationLayout->setContentsMargins(0, 0, 0, 0);
    conversationLayout->setSpacing(0);
    _timeline = new QTextBrowser(conversation);
    _timeline->setObjectName("ChatTimeline");
    _timeline->setOpenLinks(false);
    _timeline->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    _timeline->document()->setDocumentMargin(0);
    conversationLayout->addWidget(_timeline, 1);
    auto composerArea = new QWidget(conversation);
    auto composerLayout = new QVBoxLayout(composerArea);
    composerLayout->setContentsMargins(16, 0, 16, 4);
    composerLayout->setSpacing(2);
    _composer = new QPlainTextEdit(composerArea);
    _composer->setObjectName("ChatComposer");
    _composer->setTabChangesFocus(true);
    _composer->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    _composer->installEventFilter(this);
    composerLayout->addWidget(_composer);
    _composerNote = new QLabel(composerArea);
    _composerNote->setTextFormat(Qt::PlainText);
    _composerNote->setObjectName("ChatComposerNote");
    _composerNote->setFixedHeight(18);
    composerLayout->addWidget(_composerNote);
    conversationLayout->addWidget(composerArea);
    _pages->addWidget(conversation);

    // page 3: friends, with Discord's tabs
    auto friendsPage = new QWidget(_pages);
    auto friendsLayout = new QVBoxLayout(friendsPage);
    friendsLayout->setContentsMargins(0, 8, 0, 0);
    friendsLayout->setSpacing(6);
    auto tabs = new QHBoxLayout();
    tabs->setContentsMargins(16, 0, 16, 0);
    tabs->setSpacing(8);
    // Blocked: people on other Matrix servers you blocked, shown while there are any
    static const QList<QPair<QString, QString>> TABS { { "online", "Online" }, { "all", "All" }, { "pending", "Pending" },
                                                       { "blocked", "Blocked" }, { "add", "Add Friend" } };
    for (const auto& tab : TABS) {
        auto button = new QPushButton(tab.second, friendsPage);
        button->setObjectName(tab.first == "add" ? "ChatAddTab" : "ChatTab");
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        QString id = tab.first;
        connect(button, &QPushButton::clicked, this, [this, id] { setFriendsTab(id); });
        tabs->addWidget(button);
        _friendsTabs.insert(tab.first, button);
    }
    tabs->addStretch(1);
    friendsLayout->addLayout(tabs);
    _addFriendNote = new QLabel(friendsPage);
    _addFriendNote->setTextFormat(Qt::PlainText);
    _addFriendNote->setObjectName("ChatFriendsNote");
    _addFriendNote->setContentsMargins(16, 0, 16, 0);
    _addFriendNote->setWordWrap(true);
    _addFriendNote->hide();
    friendsLayout->addWidget(_addFriendNote);
    _friendsPages = new QStackedWidget(friendsPage);
    friendsLayout->addWidget(_friendsPages, 1);
    auto listPage = new QWidget(_friendsPages);
    auto listLayout = new QVBoxLayout(listPage);
    listLayout->setContentsMargins(0, 0, 0, 0);
    _friendsList = new QListWidget(listPage);
    _friendsList->setObjectName("ChatFriends");
    _friendsList->setSelectionMode(QAbstractItemView::NoSelection);
    _friendsList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    _friendsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listLayout->addWidget(_friendsList, 1);
    _friendsEmpty = new QLabel(listPage);
    _friendsEmpty->setTextFormat(Qt::PlainText);
    _friendsEmpty->setObjectName("ChatState");
    _friendsEmpty->setAlignment(Qt::AlignCenter);
    _friendsEmpty->setWordWrap(true);
    listLayout->addWidget(_friendsEmpty, 1);
    _friendsPages->addWidget(listPage);
    auto addPage = new QWidget(_friendsPages);
    auto addLayout = new QVBoxLayout(addPage);
    addLayout->setContentsMargins(16, 12, 16, 12);
    addLayout->setSpacing(8);
    auto addTitle = new QLabel("Add Friend", addPage);
    addTitle->setObjectName("ChatAddFriendTitle");
    addLayout->addWidget(addTitle);
    auto addText = new QLabel("You can add friends with their Darkride username.", addPage);
    addText->setObjectName("ChatFriendStatus");
    addLayout->addWidget(addText);
    auto addRow = new QHBoxLayout();
    _addFriendName = new QLineEdit(addPage);
    _addFriendName->setObjectName("ChatAddFriendName");
    _addFriendName->setPlaceholderText("Their username");
    addRow->addWidget(_addFriendName, 1);
    auto send = new QPushButton("Send Friend Request", addPage);
    addRow->addWidget(send);
    addLayout->addLayout(addRow);
    addLayout->addStretch(1);
    _friendsPages->addWidget(addPage);
    _pages->addWidget(friendsPage);
    connect(send, &QPushButton::clicked, this, &ChatWindow::sendFriendRequest);
    connect(_addFriendName, &QLineEdit::returnPressed, this, &ChatWindow::sendFriendRequest);
    _friendsTabs.value(_friendsTab)->setChecked(true);
    // a busy or flooded room sends timeline events faster than the conversation can be drawn: they're drawn together
    _renderTimer = new QTimer(this);
    _renderTimer->setSingleShot(true);
    _renderTimer->setInterval(RENDER_DELAY_MS);
    connect(_renderTimer, &QTimer::timeout, this, [this] {
        renderTimeline();
        markReadIfSeen();
    });
    _friendsTimer = new QTimer(this);
    _friendsTimer->setInterval(FRIENDS_REFRESH_MS);
    connect(_friendsTimer, &QTimer::timeout, this, [this] { askFriends(true); });

    connect(_timeline, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        if (url.scheme() == "https" || url.scheme() == "http") {
            QDesktopServices::openUrl(url);
        } else if (url.scheme() == "chatprofile") {
            showProfile(url.path());
        } else if (url.scheme() == "chatperson") {
            // someone on another Matrix server: no Darkride profile to show, their menu instead (Block, their id)
            int index = url.path().toInt();
            if (index >= 0 && index < _personLinks.size()) {
                showPersonMenu(_personLinks[index].value("user").toString(), _personLinks[index].value("name").toString(),
                               QCursor::pos());
            }
        } else if (url.scheme() == URL_SCHEME_HIFI) {
            // a place: gone to as one typed in Explore's address bar
            DependencyManager::get<AddressManager>()->handleLookupString(url.toString());
        } else if (url.scheme() == "chatopen") {
            int index = url.path().toInt();
            if (index >= 0 && index < _links.size()) {
                openMedia(_links[index].value("media").toObject(), _links[index].value("name").toString());
            }
        } else if (url.scheme() == "chatreact") {
            int index = url.path().toInt();
            auto service = DependencyManager::get<ChatService>();
            if (service && index >= 0 && index < _reactionLinks.size()) {
                service->react(_room, _reactionLinks[index].value("id").toString(), _reactionLinks[index].value("key").toString());
            }
        }
    });
    _timeline->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(_timeline, &QWidget::customContextMenuRequested, this, &ChatWindow::showMessageMenu);
    connect(_timeline->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (_rendering) {
            // a redraw starts the document again at the top: not the reader scrolling there
            return;
        }
        _stickToBottom = value >= _timeline->verticalScrollBar()->maximum() - 4;
        auto service = DependencyManager::get<ChatService>();
        if (value == 0 && service && !_room.isEmpty() && !_roomStart && !_loadingOlder && !_items.isEmpty() &&
            _items.size() < TIMELINE_ITEMS_MAX) {
            _loadingOlder = true;
            _anchorBottom = true;
            service->loadOlder(_room);
        }
        markReadIfSeen();
    });
    // at the bottom, the conversation stays there as what's below grows (a picture coming in, a line laid out late)
    connect(_timeline->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int maximum) {
        if (!_rendering && _stickToBottom) {
            _timeline->verticalScrollBar()->setValue(maximum);
        }
    });
    connect(_composer->document(), &QTextDocument::contentsChanged, this, &ChatWindow::fitComposer);
    connect(_roomList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item && item->data(RoomKindRole).toString() != "header") {
            selectRoom(item->data(RoomIdRole).toString());
        }
    });
    connect(_roomList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (item && item->data(RoomKindRole).toString() != "header") {
            showRooms(false);
        }
    });
    // right-click on an invite or a direct message from someone on another Matrix server: their menu (Block; from an
    // invite, Block declines it too)
    _roomList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(_roomList, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QListWidgetItem* item = _roomList->itemAt(pos);
        QString kind = item ? item->data(RoomKindRole).toString() : QString();
        if (item && (kind == "invite" || kind == "dm") && !item->data(RoomServerRole).toString().isEmpty()) {
            QJsonObject room = roomById(item->data(RoomIdRole).toString());
            bool invite = kind == "invite";
            showPersonMenu(room.value(invite ? "inviter" : "dm_user").toString(),
                           invite ? inviterName(room) : room.value("name").toString(),
                           _roomList->viewport()->mapToGlobal(pos), invite ? room.value("id").toString() : QString());
        }
    });

    // the menu's shortcut hides it again from here too (on Windows the menu's shortcuts work only in the main window)
    auto hideShortcut = new QShortcut(shortcut(), this);
    connect(hideShortcut, &QShortcut::activated, this, [] {
        gl::ViewChangeGuard guard;
        if (_dock) {
            _dock->hide();
        }
    });

    if (auto service = DependencyManager::get<ChatService>()) {
        connect(service.data(), &ChatService::stateChanged, this, &ChatWindow::updateState);
        connect(service.data(), &ChatService::roomsChanged, this, &ChatWindow::updateRooms);
        connect(service.data(), &ChatService::timelineChanged, this, &ChatWindow::updateTimeline);
        connect(service.data(), &ChatService::commandDone, this, &ChatWindow::commandDone);
        connect(service.data(), &ChatService::syncStateChanged, this, &ChatWindow::updateSync);
        connect(service.data(), &ChatService::profileChanged, this, &ChatWindow::updateState);
        connect(service.data(), &ChatService::mediaReady, this, &ChatWindow::mediaReady);
        connect(service.data(), &ChatService::ignoredChanged, this, &ChatWindow::updateBlocked);
        connect(service.data(), &ChatService::commandFailed, this, [this](const QString& op, const QString& message) {
            if (op == "send" || op == "join" || op == "leave" || op == "open" || op == "edit" || op == "delete" ||
                op == "react") {
                _composerNote->setText("Couldn't " + op + ": " + message);
            } else if (op == "ignore" || op == "unignore") {
                _composerNote->setText(QString(op == "ignore" ? "Couldn't block: " : "Couldn't unblock: ") + message);
            } else if (op == "create_dm" && !_dmWanted.isEmpty()) {
                // most often someone who has never used chat, so has no chat account to invite yet
                qCDebug(interfaceapp) << "chat: no direct message with" << _dmWanted << ":" << message;
                QString username = _dmWanted.mid(1, _dmWanted.indexOf(':') - 1);
                _dmWanted.clear();
                showFriendsPage();
                _addFriendNote->setText("Couldn't start a conversation with " + username +
                                        ". They may not have used chat yet.");
                _addFriendNote->show();
            }
            // older messages can be asked for again (a scroll to the top), not stopped for good by one failure
            if (op == "back") {
                _loadingOlder = false;
                _anchorBottom = false;
            }
        });
    }

    if (auto friends = DependencyManager::get<FriendsService>()) {
        connect(friends.data(), &FriendsService::changed, this, &ChatWindow::updateFriends);
        connect(friends.data(), &FriendsService::availabilityChanged, this, [this] {
            auto service = DependencyManager::get<ChatService>();
            updateSync(service ? service->syncState() : QString());
        });
        connect(friends.data(), &FriendsService::actionDone, this,
                [this](const QString& action, const QString& username, bool ok, const QString& message) {
            if (action == "ask") {
                _addFriendNote->setText(ok ? message : "That didn't work: " + message);
                if (ok) {
                    _addFriendName->clear();
                }
            } else if (!ok) {
                _addFriendNote->setText("That didn't work: " + message);
            } else {
                _addFriendNote->clear();
            }
            _addFriendNote->setVisible(!_addFriendNote->text().isEmpty());
        });
    }

    auto world = WorldChat::instance();
    connect(world, &WorldChat::itemsChanged, this, [this] {
        if (_room == WORLD_ROOM && !_friendsShown) {
            _items = WorldChat::instance()->items();
            if (!_renderTimer->isActive()) {
                _renderTimer->start();
            }
        }
    });
    connect(world, &WorldChat::peopleChanged, this, &ChatWindow::updateRoomTopic);
    // Local Chat's row shows the same line ("Port Amarelle · 6 here"): only that row's text, no list rebuild
    auto refreshWorldRow = [this] {
        for (int i = 0; i < _roomList->count(); i++) {
            if (_roomList->item(i)->data(RoomIdRole).toString() == WORLD_ROOM) {
                _roomList->item(i)->setData(RoomSubtitleRole, WorldChat::instance()->hereLine());
                break;
            }
        }
    };
    connect(world, &WorldChat::peopleChanged, this, refreshWorldRow);
    connect(world, &WorldChat::arrivedChanged, this, refreshWorldRow);
    // Local Chat's box comes alive on arrival, and waits again while the next world loads
    connect(world, &WorldChat::arrivedChanged, this, [this] {
        if (_room == WORLD_ROOM && !_friendsShown && _pages->currentIndex() == 2) {
            showRoomPage();
        }
    });
    connect(world, &WorldChat::unreadChanged, this, [this](int unread) {
        for (int i = 0; i < _roomList->count(); i++) {
            if (_roomList->item(i)->data(RoomIdRole).toString() == WORLD_ROOM) {
                _roomList->item(i)->setData(RoomUnreadRole, unread);
            }
        }
        if (unread > 0) {
            markReadIfSeen();
        }
    });

    applyColours();
    fitComposer();
    updateState();
}

void ChatWindow::updateState() {
    auto service = DependencyManager::get<ChatService>();
    bool ready = service && service->state() == ChatService::State::Ready;

    QString username = DependencyManager::get<AccountManager>()->getAccountInfo().getUsername();
    QString userId = service ? service->userId() : QString();
    QString shownName = service && ready && !service->profileName().isEmpty() ? service->profileName() : username;
    _userName->setText(shownName.isEmpty() ? QString("Not signed in") : shownName);
    _userAvatar->setPixmap(QPixmap::fromImage(roundAvatar(userId.isEmpty() ? username : userId,
                                                          shownName.isEmpty() ? "?" : shownName,
                                                          service && ready ? service->profileAvatar() : QString(), 32)));
    updateSync(service ? service->syncState() : QString());

    if (!ready) {
        bool inWorld = _room == WORLD_ROOM && !_friendsShown;
        if (!_room.isEmpty() && _room != WORLD_ROOM && service) {
            service->close(_room);
        }
        _room.clear();
        _friendsShown = false;
        _items = QJsonArray();
        _rooms = QJsonArray();
        _roomList->clear();
        _roomTitle->clear();
        _roomTopic->clear();
        _roomServer->hide();
        _roomBlock->hide();
        // the media folder goes with a sign-out (the library's forget), so nothing fetched before is known any more:
        // after signing in again, pictures and files are asked for again, and the last account's pictures are gone
        _mediaFiles.clear();
        _mediaWanted.clear();
        _mediaFailed.clear();
        _opening.clear();
        _pictureSizes.clear();
        _avatarImages.clear();
        qDeleteAll(_movies);
        _movies.clear();
        // Local Chat needs no chat account: it stays in the list, and chat shows it, signed out or signing in, however
        // chat was opened (Caity 11-08). Only a problem with chat itself (the account can't use it, Darkride can't be
        // reached) is shown instead, with Try Again, unless Local Chat was already in sight
        QListWidgetItem* worldRow = nullptr;
        addWorldRow(worldRow);
        if (service && (inWorld || service->state() != ChatService::State::Unavailable)) {
            selectRoom(WORLD_ROOM);
            return;
        }
        _stateText->setText(service ? service->stateText() : QString("Chat isn't running."));
        _retryButton->setVisible(service && service->state() == ChatService::State::Unavailable);
        _pages->setCurrentIndex(0);
        return;
    }
    updateRooms(service->rooms());
    askFriends();
    openWantedDm();
}

void ChatWindow::updateSync(const QString& state) {
    auto service = DependencyManager::get<ChatService>();
    if (!service || service->state() != ChatService::State::Ready) {
        _userStatus->setText(service && service->state() == ChatService::State::SigningIn ? "Signing in…" : "Offline");
    } else if (state == "running" || state == "idle") {
        auto friends = DependencyManager::get<FriendsService>();
        QString availability = friends ? friends->availability() : QString();
        _userStatus->setText(availability == "none"      ? "Online · seen by no one"
                             : availability == "all"     ? "Online · seen by everyone"
                             : availability == "friends" ? "Online · seen by friends"
                                                         : "Online");
    } else if (state == "offline" || state == "error") {
        _userStatus->setText("Reconnecting…");
    } else {
        _userStatus->setText("Connecting…");
    }
}

void ChatWindow::updateRooms(const QJsonArray& rooms) {
    _rooms = rooms;
    auto service = DependencyManager::get<ChatService>();
    QJsonArray spaces = service ? service->spaces() : QJsonArray();
    QString spaceName = spaces.isEmpty() ? QString() : spaces.first().toObject().value("name").toString();
    _spaceTitle->setText(spaceName.isEmpty() ? QString("Darkride") : spaceName);
    // channels are the rooms the space lists; direct messages, and rooms outside the space, are conversations, as
    // the web chat files them
    QList<QJsonObject> invites, channels, dms;
    for (const QJsonValue& value : rooms) {
        QJsonObject room = value.toObject();
        if (room.value("invited").toBool()) {
            // an invite from someone blocked stays out of sight (the homeserver withholds new ones too)
            if (service && service->isIgnored(room.value("inviter").toString())) {
                continue;
            }
            invites << room;
        } else if (!room.value("dm").toBool() && !room.value("space").toString().isEmpty()) {
            channels << room;
        } else {
            dms << room;
        }
    }
    // channels stay put, by name, as a server's channels do in Discord; direct messages come newest first, as the
    // library sends them
    std::sort(channels.begin(), channels.end(), [](const QJsonObject& a, const QJsonObject& b) {
        return a.value("name").toString().compare(b.value("name").toString(), Qt::CaseInsensitive) < 0;
    });

    QSignalBlocker blocker(_roomList);
    int scroll = _roomList->verticalScrollBar()->value();
    _roomList->clear();
    auto addHeader = [this](const QString& title) {
        auto item = new QListWidgetItem(title, _roomList);
        item->setData(RoomKindRole, "header");
        item->setFlags(Qt::NoItemFlags);
    };
    QListWidgetItem* current = nullptr;
    {
        auto item = new QListWidgetItem("Friends", _roomList);
        item->setData(RoomIdRole, FRIENDS_ROW);
        item->setData(RoomKindRole, "friends");
        item->setData(RoomAvatarRole, friendsIcon(28, devicePixelRatioF()));
        auto friends = DependencyManager::get<FriendsService>();
        item->setData(RoomNotificationsRole, friends ? friends->incoming().size() : 0);
        if (_friendsShown) {
            current = item;
        }
    }
    addWorldRow(current);
    auto addRoom = [&](const QJsonObject& room, const QString& kind) {
        QString id = room.value("id").toString();
        QString name = room.value("name").toString();
        // someone on another Matrix server (the invite's sender, the DM's other person, the group's maker): their
        // server is the row's second line; an invite from there is named after its sender, whatever the room is called
        QString elsewhere = kind == "invite" ? room.value("inviter").toString()
                            : kind == "dm"   ? room.value("dm_user").toString()
                            : kind == "group" ? room.value("creator").toString()
                                              : QString();
        QString server = service ? service->serverElsewhere(elsewhere) : QString();
        if (kind == "invite" && !server.isEmpty()) {
            name = inviterName(room);
        }
        auto item = new QListWidgetItem(name, _roomList);
        item->setData(RoomIdRole, id);
        item->setData(RoomKindRole, kind);
        item->setData(RoomUnreadRole, room.value("unread").toInt());
        item->setData(RoomNotificationsRole, room.value("notifications").toInt());
        if (kind != "channel") {
            item->setData(RoomAvatarRole, roundAvatar(id, name, room.value("avatar").toString(), 28));
        }
        if (kind == "invite") {
            item->setData(RoomSubtitleRole, "Invited");
        } else if (kind == "group") {
            item->setData(RoomSubtitleRole, QString("%1 Members").arg(room.value("members").toInt()));
        }
        if (!server.isEmpty()) {
            item->setData(RoomServerRole, server);
            // the whole sentence where there's room for it: the tooltip (and the invite's own page)
            QString words = kind == "invite" ? QString(room.value("dm").toBool() ? " wants to message you from "
                                                                                 : " invited you from ")
                            : kind == "dm"   ? QString(" is on ")
                                             : QString(" was made on ");
            item->setToolTip(plainToolTip((kind == "group" ? name : name + " (" + elsewhere + ")") + words + server +
                                          ", another Matrix server, not Darkride"));
        }
        if (id == _room) {
            current = item;
        }
    };
    if (!invites.isEmpty()) {
        addHeader("Invites");
        for (const auto& room : invites) {
            addRoom(room, "invite");
        }
    }
    addHeader("Channels");
    for (const auto& room : channels) {
        addRoom(room, "channel");
    }
    if (!dms.isEmpty()) {
        addHeader("Direct Messages");
        for (const auto& room : dms) {
            addRoom(room, room.value("dm").toBool() ? "dm" : "group");
        }
    }
    if (current) {
        _roomList->setCurrentItem(current);
    }
    _roomList->verticalScrollBar()->setValue(scroll);
    blocker.unblock();

    if (_friendsShown) {
        // the Friends page stays up
    } else if (_room.isEmpty() || !current) {
        // chat starts on Local Chat, the conversation of the place you're in (Caity 11-08), and goes back to it when
        // the room in sight goes (left, or taken away)
        selectRoom(WORLD_ROOM);
    } else {
        // an invitation accepted here or elsewhere becomes a room to talk in
        showRoomPage();
    }
}

void ChatWindow::addWorldRow(QListWidgetItem*& current) {
    auto item = new QListWidgetItem("Local Chat", _roomList);
    item->setData(RoomIdRole, WORLD_ROOM);
    item->setData(RoomKindRole, "world");
    item->setData(RoomAvatarRole, worldIcon(28, devicePixelRatioF()));
    item->setData(RoomUnreadRole, WorldChat::instance()->unread());
    item->setToolTip("What the people here type, and what AI residents and bots say");
    // the world and how many are here, as the header says it (mary, 11-29)
    item->setData(RoomSubtitleRole, WorldChat::instance()->hereLine());
    if (_room == WORLD_ROOM && !_friendsShown) {
        current = item;
    }
}

QJsonObject ChatWindow::roomById(const QString& room) const {
    if (room == WORLD_ROOM) {
        return { { "id", WORLD_ROOM }, { "name", "Local Chat" }, { "world", true },
                 { "unread", WorldChat::instance()->unread() } };
    }
    for (const QJsonValue& value : _rooms) {
        if (value.toObject().value("id").toString() == room) {
            return value.toObject();
        }
    }
    return QJsonObject();
}

void ChatWindow::selectRoom(const QString& room) {
    if (room == FRIENDS_ROW) {
        showFriendsPage();
        return;
    }
    auto service = DependencyManager::get<ChatService>();
    if (_friendsShown) {
        _friendsShown = false;
        if (room == _room) {
            // back to the room shown before the Friends page
            showRoomPage();
            renderTimeline();
            return;
        }
    }
    if (!service || room == _room) {
        return;
    }
    if (!_room.isEmpty() && _room != WORLD_ROOM) {
        service->close(_room);
    }
    _room = room;
    _items = QJsonArray();
    qDeleteAll(_movies);
    _movies.clear();
    _pictureUses.clear();
    // the last room's pictures go with its document; the files stay for coming back
    _timeline->document()->clear();
    _resources.clear();
    _pictured.clear();
    _roomStart = false;
    _loadingOlder = false;
    _anchorBottom = false;
    _stickToBottom = true;
    stopEditing();
    for (int i = 0; i < _roomList->count(); i++) {
        if (_roomList->item(i)->data(RoomIdRole).toString() == room) {
            QSignalBlocker blocker(_roomList);
            _roomList->setCurrentRow(i);
        }
    }
    if (room == WORLD_ROOM) {
        // this world's lines from the start; nothing older to load
        _items = WorldChat::instance()->items();
        _roomStart = true;
    } else if (!roomById(room).value("invited").toBool()) {
        service->open(room);
    }
    showRoomPage();
    renderTimeline();
}

void ChatWindow::showRoomPage() {
    QJsonObject room = roomById(_room);
    bool dm = room.value("dm").toBool();
    bool invited = room.value("invited").toBool();
    QString name = room.value("name").toString();
    QString mark = dm ? "@" : room.value("space").toString().isEmpty() ? "" : "#";
    QString dmUser = dm ? room.value("dm_user").toString() : QString();
    // marked by another Matrix server's mark: an invite by its sender's, a direct message by the other
    // person's, a group or channel by its maker's (its name is the maker's choice)
    QString marked = invited ? room.value("inviter").toString() : dm ? dmUser : room.value("creator").toString();
    QString server = serverElsewhere(marked);
    if (invited && dm && !server.isEmpty()) {
        name = inviterName(room);
    }
    // a direct message's person by their username too, when their display name isn't it (names needn't be unique); a
    // person elsewhere has no Darkride username, only their mark
    QString username = dm && server.isEmpty() ? localpartOf(dmUser) : QString();
    QString title = dm && !username.isEmpty() && name.compare(username, Qt::CaseInsensitive) != 0
        ? name + " · " + username
        : name;
    _roomTitle->setText(mark.isEmpty() ? title : mark + " " + title);
    updateRoomTopic();
    _roomServer->setVisible(!server.isEmpty());
    if (!server.isEmpty()) {
        _roomServer->setPixmap(QPixmap::fromImage(serverMarkImage(server, 12, devicePixelRatioF())));
        _roomServer->setToolTip(plainToolTip((dm || invited ? "On " : "Made on ") + server +
                                             ", another Matrix server, not Darkride"));
    }
    // Block or Unblock beside a direct message's person elsewhere
    auto service = DependencyManager::get<ChatService>();
    bool blockable = dm && !invited && !server.isEmpty() && !dmUser.isEmpty();
    _roomBlock->setVisible(blockable);
    if (blockable) {
        _roomBlock->setText(service && service->isIgnored(dmUser) ? "Unblock" : "Block");
    }
    // a direct message's title is the person: a click shows their card (elsewhere: their menu, Block among it)
    _roomTitle->setCursor(dm ? Qt::PointingHandCursor : Qt::ArrowCursor);
    _roomTitle->setToolTip(!dm                ? QString()
                           : !server.isEmpty() ? plainToolTip(name + " (" + (dmUser.isEmpty() ? marked : dmUser) + ") is on " +
                                                              server + ", another Matrix server, not Darkride")
                                               : plainToolTip("Show " + name + "'s profile"));
    if (invited) {
        // from someone elsewhere: "<name> wants to message you from", their server's mark on its own line, then
        // "another Matrix server, not Darkride.", and Block beside Join and Decline
        bool outside = !server.isEmpty();
        if (outside) {
            _inviteText->setText(dm ? name + " wants to message you from"
                                    : inviterName(room) + " invited you to " + name + " from");
            _inviteServer->setPixmap(QPixmap::fromImage(serverMarkImage(server, 13, devicePixelRatioF())));
            _inviteServer->setToolTip(plainToolTip(marked));
        } else {
            _inviteText->setText(dm ? name + " wants to talk with you." : "You're invited to " + name + ".");
        }
        _inviteServer->setVisible(outside);
        _inviteNote->setVisible(outside);
        _inviteBlock->setVisible(outside);
        _pages->setCurrentIndex(1);
        return;
    }
    // Local Chat's box waits, quiet, until you've arrived in the world: before that there's no one to hear it
    bool world = room.value("world").toBool();
    bool waiting = world && !WorldChat::instance()->arrived();
    _composer->setEnabled(!waiting);
    _composer->setPlaceholderText(waiting ? QString("You can chat once you've arrived")
                                  : world ? QString("Say something to the people here")
                                  : everyoneOnDarkride(room) ? "Message everyone on Darkride in #" + name
                                          : "Message " + mark + name);
    if (_pages->currentIndex() != 2) {
        _pages->setCurrentIndex(2);
        if (isActiveWindow()) {
            _composer->setFocus();
        }
    }
}

void ChatWindow::updateRoomTopic() {
    // Local Chat's header as the tablet's (mary's LOCAL-CHAT-C.md): its map pin, "Local Chat", a thin line, then where
    // you are and who's here. The pin is drawn when it comes into sight, not on every change of who's here
    const bool here = _room == WORLD_ROOM && !_friendsShown;
    if (here && _roomPin->isHidden()) {
        _roomPin->setPixmap(QPixmap::fromImage(headerPinIcon(22, devicePixelRatioF())));
    }
    _roomPin->setVisible(here);
    for (QLabel* label : { _roomTitle, _roomTopic }) {
        if (label->property("local").toBool() != here) {
            label->setProperty("local", here);
            label->style()->unpolish(label);
            label->style()->polish(label);
        }
    }
    _roomTopic->setText(here ? WorldChat::instance()->hereLine() : QString());
}

void ChatWindow::updateTimeline(const QString& room, const QJsonArray& items) {
    if (room != _room) {
        return;
    }
    _items = items;
    if (!_renderTimer->isActive()) {
        _renderTimer->start();
    }
}

void ChatWindow::commandDone(const QJsonObject& done) {
    QString op = done.value("op").toString();
    QString room = done.value("room").toString();
    if ((op == "open" || op == "back") && room == _room) {
        _roomStart = done.value("start").toBool();
        _loadingOlder = false;
        if (op == "open") {
            renderTimeline();   // the beginning of the room, or the end of "Loading…"
        }
    } else if (op == "join") {
        _room.clear();
        selectRoom(room);
    } else if (op == "create_dm" && !_dmWanted.isEmpty()) {
        // a friend's new direct message, from the Friends page
        _dmWanted.clear();
        selectRoom(room);
    } else if (op == "leave" && room == _room) {
        _room.clear();
        updateRooms(_rooms);
    }
}

QImage ChatWindow::roundAvatar(const QString& seed, const QString& name, const QString& mxc, int size) {
    if (!mxc.isEmpty()) {
        auto found = _avatarImages.constFind(mxc);
        if (found != _avatarImages.constEnd() && !found->isNull()) {
            return roundImage(*found, size, devicePixelRatioF());
        }
        requestMedia("avatar|" + mxc, QJsonObject { { "url", mxc } }, AVATAR_FETCH_SIZE, AVATAR_FETCH_SIZE, true);
    }
    return avatarImage(seed, name, size, devicePixelRatioF());
}

QString ChatWindow::avatarSource(const QString& seed, const QString& name, const QString& mxc) {
    QUrl source("avatar:" + QString::number(qHash(seed + "\n" + initialOf(name) + "\n" + mxc)));
    bool loaded = !mxc.isEmpty() && _avatarImages.contains(mxc);
    if (!_resources.contains(source) || (loaded && !_pictured.contains(source))) {
        _timeline->document()->addResource(QTextDocument::ImageResource, source, roundAvatar(seed, name, mxc, 40));
        _resources.insert(source);
        if (loaded) {
            _pictured.insert(source);
        }
    }
    if (!mxc.isEmpty() && !loaded) {
        // the letter until the picture comes
        _pictureUses.insert("avatar|" + mxc, { source, QSize(40, 40), true });
    }
    return source.toString();
}

QString ChatWindow::mediaHtml(const QJsonObject& item) {
    QString kind = item.value("kind").toString();
    QString body = item.value("body").toString();
    QJsonObject media = item.value("media").toObject();
    QString muted = COLOUR_MUTED.name();
    QString mimetype = media.value("mimetype").toString();
    qint64 size = (qint64)media.value("size").toDouble();
    QJsonValue source = media.value("source");
    QJsonValue thumbnail = media.value("thumbnail_source");
    bool encrypted = source.toObject().contains("file");

    int link = _links.size();
    _links.append(QJsonObject { { "media", media }, { "name", body } });
    QString open = QString("chatopen:%1").arg(link);

    // a picture, or a video's still: what to fetch to show it, and how big
    QString key;
    QJsonValue shownSource;
    int width = 0, height = 0;
    QSize own((int)media.value("width").toDouble(), (int)media.value("height").toDouble());
    // (a size the message gives: one that gives none gets the server's still, not the whole file)
    if (kind == "image" && mimetype == "image/gif" && !encrypted && size > 0 && size <= GIF_PLAY_MAX_BYTES) {
        key = "file|" + compactJson(source);   // the whole GIF, to play it
        shownSource = source;
    } else if (kind == "image" || kind == "video") {
        QSize box = pictureBox(own, _pictureMax);
        if (!thumbnail.isNull() && !thumbnail.isUndefined() && (encrypted || kind == "video")) {
            // an encrypted picture's server can't make thumbnails of it: the sender's own, decrypted here
            key = "file|" + compactJson(thumbnail);
            shownSource = thumbnail;
        } else if (kind == "image" && !encrypted) {
            width = (int)std::ceil(box.width() * devicePixelRatioF());
            height = (int)std::ceil(box.height() * devicePixelRatioF());
            key = QString("thumb|%1|%2x%3").arg(compactJson(source)).arg(width).arg(height);
            shownSource = source;
        } else if (kind == "image") {
            key = "file|" + compactJson(source);
            shownSource = source;
        }
    }

    QString html;
    if (!key.isEmpty()) {
        QSize box = pictureBox(_pictureSizes.value(key, own), _pictureMax);
        QUrl resource("picture:" + QString::number(qHash(key + QString("|%1x%2").arg(box.width()).arg(box.height()))));
        _pictureUses.insert(key, { resource, box, false });
        if (_mediaFiles.contains(key)) {
            if (QMovie* movie = _movies.value(key)) {
                if (!_resources.contains(resource)) {
                    _timeline->document()->addResource(QTextDocument::ImageResource, resource,
                                                       boxedImage(movie->currentImage(), box, devicePixelRatioF()));
                }
            } else if (!_resources.contains(resource)) {
                showPicture(key, _mediaFiles.value(key));
            }
        } else {
            if (!_resources.contains(resource)) {
                _timeline->document()->addResource(QTextDocument::ImageResource, resource,
                                                   boxedImage(QImage(), box, devicePixelRatioF()));
            }
            requestMedia(key, shownSource, width, height);
        }
        _resources.insert(resource);
        html += QString("<a href=\"%1\"><img src=\"%2\" width=\"%3\" height=\"%4\"></a>")
                    .arg(open, resource.toString())
                    .arg(box.width())
                    .arg(box.height());
        if (kind == "image") {
            return html;
        }
        html += "<br>";
    }
    // a file, a sound, or a video under its still: its name to open it by, and its size
    static const QMap<QString, QString> words { { "file", "File" }, { "video", "Video" }, { "audio", "Sound" },
                                               { "image", "Image" } };
    html += QString("<span style=\"color:%1;\">%2:</span> <a href=\"%3\">%4</a>")
                .arg(muted, words.value(kind), open, body.toHtmlEscaped());
    QString bytes = sizeText(size);
    if (!bytes.isEmpty()) {
        html += QString(" <span style=\"color:%1; font-size:12px;\">%2</span>").arg(muted, bytes);
    }
    return html;
}

void ChatWindow::requestMedia(const QString& key, const QJsonValue& source, int width, int height, bool crop) {
    auto service = DependencyManager::get<ChatService>();
    if (!service || _mediaFiles.contains(key) || _mediaWanted.contains(key) || _mediaFailed.contains(key)) {
        return;
    }
    _mediaWanted.insert(key);
    service->fetchMedia(key, source, width, height, crop);
}

void ChatWindow::mediaReady(const QString& key, const QString& path, const QString& error) {
    if (!_mediaWanted.remove(key)) {
        return;
    }
    if (path.isEmpty()) {
        // asked for once: a picture the server hasn't got stays a letter or an empty frame
        qCDebug(interfaceapp) << "chat: no media for" << key << error;
        _mediaFailed.insert(key);
        _opening.remove(key);
        return;
    }
    _mediaFiles.insert(key, path);

    if (key.startsWith("avatar|")) {
        QString mxc = key.mid(7);
        QImage image(path);
        if (image.isNull()) {
            return;
        }
        _avatarImages.insert(mxc, image);
        for (const PictureUse& use : _pictureUses.values(key)) {
            _timeline->document()->addResource(QTextDocument::ImageResource, use.resource,
                                               roundImage(image, use.box.width(), devicePixelRatioF()));
            _pictured.insert(use.resource);
        }
        _pictureUses.remove(key);
        _timeline->viewport()->update();
        // the room list and the corner have their own copies
        updateState();
        return;
    }

    auto opening = _opening.find(key);
    if (opening != _opening.end()) {
        QString name = opening.value();
        _opening.erase(opening);
        openDownload(path, name);
    }
    if (_pictureUses.contains(key)) {
        showPicture(key, path);
    }
}

void ChatWindow::showPicture(const QString& key, const QString& path) {
    QImageReader reader(path);
    QSize own = reader.size();
    if (own.isValid() && !_pictureSizes.contains(key)) {
        // a message that didn't say how big its picture is: laid out again at the picture's own size
        QList<PictureUse> uses = _pictureUses.values(key);
        QSize unknown = pictureBox(QSize(), _pictureMax);
        if (!uses.isEmpty() && uses.first().box == unknown && pictureBox(own, _pictureMax) != unknown) {
            _pictureSizes.insert(key, own);
            QTimer::singleShot(0, this, [this] { renderTimeline(); });
            return;
        }
    }
    // the file itself decides, not what the message said about it
    qint64 pixels = own.isValid() ? (qint64)own.width() * own.height() : 0;
    if (pixels > PICTURE_MAX_PIXELS) {
        qCDebug(interfaceapp) << "chat: a picture of" << own << "isn't shown here";
        return;
    }
    bool animate = QFileInfo(path).size() <= GIF_PLAY_MAX_BYTES && pixels <= GIF_PLAY_MAX_PIXELS;
    if (animate && reader.supportsAnimation() && reader.imageCount() > 1) {
        if (_movies.contains(key)) {
            return;
        }
        auto movie = new QMovie(path, QByteArray(), this);
        _movies.insert(key, movie);
        connect(movie, &QMovie::frameChanged, this, [this, key] {
            QMovie* movie = _movies.value(key);
            if (!movie) {
                return;
            }
            QImage frame = movie->currentImage();
            for (const PictureUse& use : _pictureUses.values(key)) {
                _timeline->document()->addResource(QTextDocument::ImageResource, use.resource,
                                                   boxedImage(frame, use.box, devicePixelRatioF()));
            }
            _timeline->viewport()->update();
        });
        movie->start();
        return;
    }
    // (a GIF too big to play shows its first frame) decoded no bigger than the conversation shows it
    QSize most = _pictureMax * devicePixelRatioF();
    if (own.isValid() && (own.width() > most.width() || own.height() > most.height())) {
        reader.setScaledSize(own.scaled(most, Qt::KeepAspectRatio));
    }
    QImage image = reader.read();
    for (const PictureUse& use : _pictureUses.values(key)) {
        _timeline->document()->addResource(QTextDocument::ImageResource, use.resource,
                                           boxedImage(image, use.box, devicePixelRatioF()));
    }
    _timeline->viewport()->update();
}

void ChatWindow::openMedia(const QJsonObject& media, const QString& name) {
    QJsonValue source = media.value("source");
    if (source.isUndefined() || source.isNull()) {
        return;
    }
    QString key = "file|" + compactJson(source);
    _opening.insert(key, name);
    if (_mediaFiles.contains(key)) {
        _mediaWanted.insert(key);
        mediaReady(key, _mediaFiles.value(key), QString());
        return;
    }
    _composerNote->setText("Opening " + name + "…");
    QTimer::singleShot(4000, _composerNote, &QLabel::clear);
    requestMedia(key, source);
}

void ChatWindow::openDownload(const QString& path, const QString& name) {
    // what the file is, from its content (never the name or the type the sender gave): a picture (not SVG, which can
    // carry scripts), a video, a sound or a PDF opens in the system's viewer
    QMimeType type = QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchContent);
    QString kind = type.name();
    bool viewable = ((kind.startsWith("image/") && !kind.startsWith("image/svg")) || kind.startsWith("video/") ||
                     kind.startsWith("audio/") || kind == "application/pdf");
    static const QHash<QString, QString> SUFFIXES { { "image/jpeg", "jpg" },   { "image/tiff", "tiff" },
                                                    { "video/quicktime", "mov" }, { "audio/mpeg", "mp3" },
                                                    { "audio/mp4", "m4a" },    { "video/mp4", "mp4" } };
    QString suffix = SUFFIXES.value(kind, type.preferredSuffix());
    QString base = safeBaseName(name);
    if (viewable && !suffix.isEmpty()) {
        QString folder = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath("darkride-chat");
        QDir().mkpath(folder);
        QString copy = QDir(folder).filePath(base + "." + suffix);
        QFile::remove(copy);
        if (QFile::copy(path, copy)) {
            markDownloaded(copy);
            QDesktopServices::openUrl(QUrl::fromLocalFile(copy));
        }
        return;
    }
    // anything else (a program, a script, an archive, any other document): saved where the person chooses, marked as
    // downloaded, and not opened
    qCDebug(interfaceapp) << "chat: a file of type" << kind << "is offered to save, not opened";
    QString theirs = QFileInfo(name).suffix();
    static const QRegularExpression SHORT_SUFFIX("^[A-Za-z0-9]{1,8}$");
    QString suggested = base + (SHORT_SUFFIX.match(theirs).hasMatch() ? "." + theirs : QString());
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QString target = QFileDialog::getSaveFileName(this, "Save File", QDir(downloads).filePath(suggested));
    if (target.isEmpty()) {
        return;
    }
    QFile::remove(target);   // the dialog has asked about replacing it
    bool saved = QFile::copy(path, target);
    if (saved) {
        markDownloaded(target);
    }
    _composerNote->setText(saved ? "Saved " + QFileInfo(target).fileName() + "." : QString("Couldn't save the file there."));
    QTimer::singleShot(4000, _composerNote, &QLabel::clear);
}

void ChatWindow::renderTimeline() {
    if (_renderTimer) {
        _renderTimer->stop();   // drawn now: a draw waiting for the burst's end isn't needed
    }
    QScrollBar* scroll = _timeline->verticalScrollBar();
    int fromBottom = scroll->maximum() - scroll->value();
    int fromTop = scroll->value();

    QJsonObject room = roomById(_room);
    QString name = room.value("name").toString();
    bool dm = room.value("dm").toBool();
    bool world = room.value("world").toBool();
    QString muted = COLOUR_MUTED.name();
    // made again below, as the messages are; the GIFs playing carry on
    _pictureUses.clear();
    _links.clear();
    _reactionLinks.clear();
    _personLinks.clear();
    _tableItems.clear();
    auto service = DependencyManager::get<ChatService>();
    // the names the conversation knows, for who reacted
    QHash<QString, QString> names;
    for (const QJsonValue& value : _items) {
        QJsonObject item = value.toObject();
        if (!item.value("name").toString().isEmpty()) {
            names.insert(item.value("sender").toString(), item.value("name").toString());
        }
    }

    QString html = "<html><body style=\"font-size:15px;\">";
    if (_items.isEmpty() && !_roomStart) {
        html += QString("<p style=\"color:%1; margin:24px 16px;\">Loading…</p>").arg(muted);
    }
    if (_roomStart && world) {
        html += QString("<p style=\"margin:32px 16px 4px 16px; font-size:28px; font-weight:bold;\">Local Chat</p>"
                        "<p style=\"color:%1; margin:0 16px 8px 16px;\">What the people here type, and what AI "
                        "residents and bots say. Everyone in this world sees what you write here. It isn't kept: "
                        "each world starts empty. Press Enter in the world to talk, / for a command.</p>")
                    .arg(muted);
    } else if (_roomStart) {
        // the room's first message is here: a welcome, as Discord starts a channel (a person elsewhere: their mark)
        QString welcomeMark = dm ? serverMarkHtml(serverElsewhere(room.value("dm_user").toString()), 13) : QString();
        html += QString("<p style=\"margin:32px 16px 4px 16px; font-size:28px; font-weight:bold;\">%1</p>")
                    .arg(dm ? name.toHtmlEscaped() + (welcomeMark.isEmpty() ? QString() : "&nbsp;" + welcomeMark)
                            : "Welcome to #" + name.toHtmlEscaped());
        html += QString("<p style=\"color:%1; margin:0 16px 8px 16px;\">%2</p>")
                    .arg(muted, dm ? "This is the beginning of your direct messages with " + name.toHtmlEscaped() + "."
                                   : "This is the start of the #" + name.toHtmlEscaped() + " channel.");
    } else if (_loadingOlder) {
        html += QString("<p style=\"color:%1; margin:12px 16px;\">Loading…</p>").arg(muted);
    }

    QString lastSender;
    qint64 lastTs = 0;
    QDate lastDay;
    for (int index = 0; index < _items.size(); index++) {
        QJsonObject item = _items[index].toObject();
        qint64 ts = (qint64)item.value("ts").toDouble();
        QString sender = item.value("sender").toString();
        // what someone blocked sent before the block stays out of sight too (the homeserver withholds what's new)
        if (!world && service && service->isIgnored(sender)) {
            continue;
        }
        QString senderName = item.value("name").toString();
        if (senderName.isEmpty()) {
            senderName = localpartOf(sender);
        }
        QDate day = QDateTime::fromMSecsSinceEpoch(ts).date();
        if (day != lastDay) {
            html += QString("<p align=\"center\" style=\"color:%1; font-size:12px; font-weight:500; margin:20px 16px 4px 16px;\">"
                            "%2</p>")
                        .arg(muted, dayText(ts));
            lastDay = day;
            lastSender.clear();
        }

        QString kind = item.value("kind").toString();
        QString body = item.value("body").toString();
        // in Local Chat, a sender the world hasn't named yet is told apart by their session
        QString group = sender.isEmpty() ? item.value("session").toString() : sender;
        if (kind == "notice" && group.isEmpty()) {
            // a line only you see: a command's answer in Local Chat
            _tableItems.append(-1);
            html += QString("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"margin-top:10px;\"><tr>"
                            "<td width=\"72\"></td><td style=\"color:%1; padding-right:16px;\">"
                            "<span style=\"white-space:pre-wrap;\">%2</span></td></tr></table>")
                        .arg(muted, richBody(body));
            lastSender.clear();
            continue;
        }
        if (kind == "member") {
            // "Judas joined.", "Caitlyn invited Judas.": a line of its own, as the web chat draws it
            QString user = item.value("user_name").toString().toHtmlEscaped();
            QString by = senderName.toHtmlEscaped();
            QString change = item.value("change").toString();
            static const QMap<QString, QString> lines {
                { "joined", "%1 joined." }, { "left", "%1 left." }, { "invited", "%2 invited %1." },
                { "kicked", "%2 removed %1." }, { "banned", "%2 banned %1." },
                { "declined", "%1 declined the invitation." }, { "uninvited", "%2 took back %1's invitation." } };
            QString form = lines.value(change, "%1 changed.");
            QString userHtml = "<span style=\"color:" + COLOUR_TEXT.name() + ";\">" + user + "</span>";
            QString byHtml = "<span style=\"color:" + COLOUR_TEXT.name() + ";\">" + by + "</span>";
            // someone elsewhere: their mark after their name
            QString userMark = serverMarkHtml(serverElsewhere(item.value("user").toString()));
            QString byMark = serverMarkHtml(serverElsewhere(sender));
            if (!userMark.isEmpty()) {
                userHtml += "&nbsp;" + userMark;
            }
            if (!byMark.isEmpty()) {
                byHtml += "&nbsp;" + byMark;
            }
            QString line = form.contains("%2") ? form.arg(userHtml, byHtml) : form.arg(userHtml);
            bool away = change == "left" || change == "kicked" || change == "banned";
            _tableItems.append(-1);
            html += QString("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"margin-top:10px;\"><tr>"
                            "<td width=\"72\" align=\"center\" style=\"color:%1;\">%2</td>"
                            "<td style=\"color:%3; padding-right:16px;\">%4&nbsp;&nbsp;"
                            "<span style=\"font-size:12px;\">%5</span></td></tr></table>")
                        .arg(away ? COLOUR_RED.name() : COLOUR_GREEN.name(), away ? "←" : "→", muted, line,
                             whenText(ts));
            lastSender.clear();
            continue;
        }
        QString text;
        if (kind == "text") {
            text = richBody(body);
        } else if (kind == "notice") {
            text = QString("<span style=\"color:%1;\">%2</span>").arg(muted, richBody(body));
        } else if (kind == "emote") {
            text = "<i>* " + senderName.toHtmlEscaped() + " " + richBody(body) + "</i>";
        } else if (kind == "image" || kind == "file" || kind == "video" || kind == "audio") {
            text = mediaHtml(item);
        } else if (kind == "undecryptable") {
            text = QString("<i style=\"color:%1;\">An encrypted message this device can't read yet.</i>").arg(muted);
        } else {
            text = QString("<i style=\"color:%1;\">A message this chat can't show yet.</i>").arg(muted);
        }
        QString state = item.value("state").toString();
        if (state == "sending" || state == "waiting") {
            text = QString("<span style=\"color:%1;\">%2</span>").arg(muted, text);
        } else if (state == "failed") {
            text += QString(" <span style=\"color:%1; font-size:12px;\">Not sent</span>").arg(COLOUR_RED.name());
        }
        if (item.value("edited").toBool()) {
            text += QString(" <span style=\"color:%1; font-size:11px;\">(edited)</span>").arg(muted);
        }
        if (kind != "image" && kind != "video") {
            text = "<span style=\"white-space:pre-wrap;\">" + text + "</span>";
        } else {
            text = "<div style=\"margin-top:4px;\">" + text + "</div>";
        }
        text += reactionsHtml(item, names);

        bool grouped = group == lastSender && ts - lastTs < GROUP_GAP_MS;
        _tableItems.append(index);
        if (grouped) {
            html += QString("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"margin-top:2px;\"><tr>"
                            "<td width=\"72\"></td><td style=\"padding-right:16px;\">%1</td></tr></table>")
                        .arg(text);
        } else {
            // the name opens their card; the username beside a display name that isn't it, since display names
            // needn't be unique (as the nametag shows both)
            QString username = localpartOf(sender);
            QString nameHtml = QString("<span style=\"color:%1; font-weight:500;\">%2</span>")
                                   .arg(COLOUR_CYAN.name(), senderName.toHtmlEscaped());
            QString senderServer = world ? QString() : serverElsewhere(sender);
            if (!senderServer.isEmpty()) {
                // someone on another Matrix server: their server's mark after the name, and no Darkride username or
                // card (a Darkride account with the same name isn't them); the name opens their menu (Block)
                int link = _personLinks.size();
                _personLinks.append(QJsonObject { { "user", sender }, { "name", senderName } });
                nameHtml = "<a href=\"chatperson:" + QString::number(link) + "\" title=\"" +
                           (senderName + " (" + sender + ")").toHtmlEscaped() + "\">" + nameHtml + "</a>&nbsp;" +
                           serverMarkHtml(senderServer);
            } else if (!username.isEmpty()) {
                nameHtml = QString("<a href=\"chatprofile:%1\" title=\"Show profile\">%2</a>")
                               .arg(username.toHtmlEscaped(), nameHtml);
            }
            if (senderServer.isEmpty() && !username.isEmpty() && senderName.compare(username, Qt::CaseInsensitive) != 0) {
                nameHtml += QString("&nbsp;<span style=\"color:%1; font-size:12px;\">%2</span>")
                                .arg(muted, username.toHtmlEscaped());
            }
            // an AI resident's or a bot's mark in Local Chat, as their nametag shows it (WorldChat)
            QString mark = item.value("mark").toString();
            if (!mark.isEmpty()) {
                nameHtml += QString("&nbsp;<span style=\"color:%1; font-size:12px;\">%2</span>")
                                .arg(muted, mark.toHtmlEscaped());
            }
            html += QString("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"margin-top:14px;\"><tr>"
                            "<td width=\"72\" valign=\"top\" style=\"padding-left:16px; padding-top:2px;\">"
                            "<img src=\"%1\" width=\"40\" height=\"40\"></td>"
                            "<td valign=\"top\" style=\"padding-right:16px;\">"
                            "%2&nbsp;&nbsp;"
                            "<span style=\"color:%3; font-size:12px;\">%4</span><br>%5</td></tr></table>")
                        .arg(avatarSource(group, senderName, item.value("avatar").toString()), nameHtml, muted,
                             whenText(ts), text);
        }
        lastSender = group;
        lastTs = ts;
    }
    html += "<p style=\"margin:0 0 12px 0;\"></p></body></html>";
    _rendering = true;
    _timeline->setHtml(html);
    // laid out whole now: left to itself the document lays out a long conversation in steps afterwards, and "the
    // bottom" would be found too soon
    _timeline->document()->size();

    // stay at the bottom when there; keep one's place when reading back; older messages loading come in above
    if (_anchorBottom) {
        scroll->setValue(scroll->maximum() - fromBottom);
    } else if (_stickToBottom) {
        scroll->setValue(scroll->maximum());
    } else {
        scroll->setValue(fromTop);
    }
    _rendering = false;
    if (!_items.isEmpty()) {
        _anchorBottom = false;
    }
}

void ChatWindow::sendMessage() {
    auto service = DependencyManager::get<ChatService>();
    QString text = _composer->toPlainText();
    while (text.endsWith('\n') || text.endsWith(' ')) {
        text.chop(1);
    }
    if (!_editingId.isEmpty()) {
        // an edit to nothing would be a delete: that has its own item in the message's menu
        if (service && !text.trimmed().isEmpty()) {
            for (const QJsonValue& value : _items) {
                QJsonObject item = value.toObject();
                if (item.value("id").toString() == _editingId && item.value("body").toString() != text) {
                    service->edit(_room, _editingId, text);
                }
            }
        }
        stopEditing();
        return;
    }
    if (_room == WORLD_ROOM) {
        // to everyone here (or a /command); opened with Enter in the world, back to it after, as the old in-world
        // chat did
        if (!text.trimmed().isEmpty()) {
            WorldChat::instance()->send(text);
            _composer->clear();
            _composerNote->clear();
            _stickToBottom = true;
        }
        if (_worldByKey) {
            backToWorld(false);
        }
        return;
    }
    if (!service || _room.isEmpty() || text.trimmed().isEmpty()) {
        return;
    }
    service->send(_room, text);
    _composer->clear();
    _composerNote->clear();
    // one's own message is the newest: down to it, and staying there as it comes in
    _stickToBottom = true;
    QScrollBar* scroll = _timeline->verticalScrollBar();
    scroll->setValue(scroll->maximum());
}

QString ChatWindow::reactionsHtml(const QJsonObject& item, const QHash<QString, QString>& names) {
    QJsonArray reactions = item.value("reactions").toArray();
    if (reactions.isEmpty()) {
        return QString();
    }
    QString html = "<div style=\"margin-top:4px; font-size:13px;\">";
    for (const QJsonValue& value : reactions) {
        QJsonObject reaction = value.toObject();
        QStringList who;
        for (const QJsonValue& sender : reaction.value("senders").toArray()) {
            QString server = serverElsewhere(sender.toString());
            who.append(names.value(sender.toString(), localpartOf(sender.toString())) +
                       (server.isEmpty() ? QString() : " · " + server));
        }
        bool mine = reaction.value("mine").toBool();
        _reactionLinks.append(QJsonObject { { "id", item.value("id") }, { "key", reaction.value("key") } });
        html += QString("<a href=\"chatreact:%1\" title=\"%2\"><span style=\"background-color:%3; color:%4;\">"
                        "&nbsp;%5&nbsp;%6&nbsp;</span></a>&nbsp; ")
                    .arg(QString::number(_reactionLinks.size() - 1), who.join(", ").toHtmlEscaped(),
                         (mine ? COLOUR_CHIP_MINE : COLOUR_CHIP).name(), (mine ? COLOUR_CYAN : COLOUR_TEXT).name(),
                         reaction.value("key").toString().toHtmlEscaped(),
                         QString::number(reaction.value("count").toInt()));
    }
    return html + "</div>";
}

int ChatWindow::messageAt(const QPoint& pos) const {
    // each message is a table of its own at the top of the document (renderTimeline notes them in _tableItems)
    QTextFrame* root = _timeline->document()->rootFrame();
    QTextFrame* frame = _timeline->cursorForPosition(pos).currentFrame();
    if (!frame || frame == root) {
        return -1;
    }
    while (frame->parentFrame() && frame->parentFrame() != root) {
        frame = frame->parentFrame();
    }
    int table = root->childFrames().indexOf(frame);
    return table >= 0 && table < _tableItems.size() ? _tableItems[table] : -1;
}

void ChatWindow::showMessageMenu(const QPoint& pos) {
    QPoint documentPos = pos + QPoint(_timeline->horizontalScrollBar()->value(), _timeline->verticalScrollBar()->value());
    QMenu* menu = _timeline->createStandardContextMenu(documentPos);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto service = DependencyManager::get<ChatService>();
    int index = messageAt(pos);
    QJsonObject item = index >= 0 && index < _items.size() ? _items[index].toObject() : QJsonObject();
    QString id = item.value("id").toString();
    bool sent = item.value("state").toString() == "sent";
    QList<QAction*> standard = menu->actions();
    QAction* first = standard.isEmpty() ? nullptr : standard.first();
    if (service && !id.isEmpty() && sent && item.value("kind").toString() != "member") {
        // a row of quick reactions on top, then the message's own items, then the browser's (Copy, Select All)
        auto row = new QWidget(menu);
        auto rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(4, 2, 4, 4);
        rowLayout->setSpacing(4);
        for (const QString& key : QUICK_REACTIONS) {
            auto button = new QToolButton(row);
            button->setObjectName("ChatQuickReaction");
            button->setText(key);
            button->setAutoRaise(true);
            connect(button, &QToolButton::clicked, menu, [this, menu, id, key] {
                if (auto service = DependencyManager::get<ChatService>()) {
                    service->react(_room, id, key);
                }
                menu->close();
            });
            rowLayout->addWidget(button);
        }
        auto rowAction = new QWidgetAction(menu);
        rowAction->setDefaultWidget(row);
        menu->insertAction(first, rowAction);
        menu->insertSeparator(first);
        if (item.value("editable").toBool()) {
            QAction* edit = new QAction("Edit Message", menu);
            connect(edit, &QAction::triggered, this, [this, item] { startEditing(item); });
            menu->insertAction(first, edit);
        }
        QString kind = item.value("kind").toString();
        if (kind == "text" || kind == "emote" || kind == "notice") {
            QAction* copy = new QAction("Copy Text", menu);
            QString body = item.value("body").toString();
            connect(copy, &QAction::triggered, this, [body] { QApplication::clipboard()->setText(body); });
            menu->insertAction(first, copy);
        }
        if (item.value("own").toBool()) {
            QAction* remove = new QAction("Delete Message", menu);
            connect(remove, &QAction::triggered, this, [this, item] { deleteMessage(item); });
            menu->insertAction(first, remove);
        }
        // its sender on another Matrix server: Block (or Unblock) them, the Matrix ignore list
        QString sender = item.value("sender").toString();
        if (!serverElsewhere(sender).isEmpty()) {
            QString senderName = item.value("name").toString().isEmpty() ? localpartOf(sender)
                                                                           : item.value("name").toString();
            QAction* block = new QAction(service->isIgnored(sender) ? "Unblock Sender" : "Block Sender", menu);
            connect(block, &QAction::triggered, this, [this, sender, senderName] { blockElsewhere(sender, senderName); });
            menu->insertAction(first, block);
        }
        if (first) {
            menu->insertSeparator(first);
        }
    }
    menu->popup(_timeline->viewport()->mapToGlobal(pos));
}

void ChatWindow::startEditing(const QJsonObject& item) {
    _editingId = item.value("id").toString();
    _composer->setPlainText(item.value("body").toString());
    _composer->moveCursor(QTextCursor::End);
    _composerNote->setText("Editing a message: Enter saves it, Esc cancels");
    _composer->setFocus();
}

void ChatWindow::stopEditing() {
    if (!_editingId.isEmpty()) {
        _editingId.clear();
        _composer->clear();
    }
    _composerNote->clear();
}

void ChatWindow::deleteMessage(const QJsonObject& item) {
    // Darkride's alert (ui/Popup.h): Cancel on the left, Delete red on the right; Return and Escape are Cancel
    popup::Alert question(popup::appIcon(), "Delete this message?", "It goes for everyone.", QString(),
                          { { "Cancel", popup::Role::Cancel }, { "Delete", popup::Role::Destructive } }, this);
    question.exec();
    auto service = DependencyManager::get<ChatService>();
    if (question.answer() == 1 && service) {
        if (_editingId == item.value("id").toString()) {
            stopEditing();
        }
        service->deleteMessage(_room, item.value("id").toString());
    }
}

void ChatWindow::markReadIfSeen() {
    auto service = DependencyManager::get<ChatService>();
    // the conversation in sight: not behind the rooms (narrow), another panel's tab or a window in front
    if (!service || _room.isEmpty() || !_timeline->isVisible() || !isActiveWindow() || _pages->currentIndex() != 2) {
        return;
    }
    QScrollBar* scroll = _timeline->verticalScrollBar();
    if (scroll->value() < scroll->maximum() - 4) {
        return;
    }
    if (_room == WORLD_ROOM) {
        WorldChat::instance()->markRead();
        return;
    }
    QJsonObject room = roomById(_room);
    if (room.value("unread").toInt() > 0 || room.value("notifications").toInt() > 0) {
        service->markRead(_room);
    }
}

void ChatWindow::fitComposer() {
    // one line to start, growing with what's typed up to eight (three in a short panel, so the conversation stays)
    int maxLines = height() < SHORT_HEIGHT ? 3 : 8;
    int lines = std::min(maxLines, std::max(1, (int)_composer->document()->size().height()));
    int height = lines * _composer->fontMetrics().lineSpacing() + 2 * (int)_composer->document()->documentMargin() + 18;
    _composer->setFixedHeight(height);
}

bool ChatWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == _me && event->type() == QEvent::MouseButtonRelease) {
        showAvailabilityMenu();
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease) {
        // a friend's name or picture on the Friends page; a direct message's title
        QString username = watched->property("profileUser").toString();
        if (watched == _roomTitle && !_friendsShown) {
            QJsonObject room = roomById(_room);
            QString userId = room.value("dm").toBool() ? room.value("dm_user").toString() : QString();
            // someone on another server: their menu, never the card of a Darkride account with the same name
            if (!serverElsewhere(userId).isEmpty()) {
                showPersonMenu(userId, room.value("name").toString(),
                               _roomTitle->mapToGlobal(QPoint(16, _roomTitle->height())));
                return true;
            }
            username = userId.mid(1, userId.indexOf(':') - 1);
        }
        if (!username.isEmpty()) {
            showProfile(username);
            return true;
        }
    }
    if (watched == _composer && event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
            sendMessage();
            return true;
        }
        if (key->key() == Qt::Key_Escape && !_editingId.isEmpty()) {
            stopEditing();
            return true;
        }
        if (key->key() == Qt::Key_Escape && _room == WORLD_ROOM && _worldByKey) {
            backToWorld(true);
            return true;
        }
        // Up in an empty message box edits your newest message, as in Discord
        if (key->key() == Qt::Key_Up && key->modifiers() == Qt::NoModifier && _editingId.isEmpty() &&
            _composer->toPlainText().isEmpty()) {
            for (int i = _items.size() - 1; i >= 0; i--) {
                QJsonObject item = _items[i].toObject();
                if (item.value("editable").toBool() && item.value("state").toString() == "sent") {
                    startEditing(item);
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ChatWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    markReadIfSeen();
    askFriends();
    _friendsTimer->start();
}

void ChatWindow::hideEvent(QHideEvent* event) {
    _friendsTimer->stop();
    QWidget::hideEvent(event);
}

void ChatWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    setNarrow(event->size().width() < NARROW_WIDTH);
    if ((event->size().height() < SHORT_HEIGHT) != (event->oldSize().height() < SHORT_HEIGHT)) {
        fitComposer();
    }
}

void ChatWindow::setNarrow(bool narrow) {
    if (narrow == _narrow) {
        return;
    }
    _narrow = narrow;
    if (narrow) {
        _sidebar->setMinimumWidth(0);
        _sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        _sidebar->setFixedWidth(SIDEBAR_WIDTH);
    }
    // the conversation first, or the rooms when there is none to show yet
    showRooms(_room.isEmpty() && !_friendsShown && _pages->currentIndex() == 2);
    _pictureMax = narrow ? PICTURE_MAX_NARROW : PICTURE_MAX;
    if (!_items.isEmpty()) {
        renderTimeline();
    }
}

void ChatWindow::showRooms(bool rooms) {
    _roomsShown = _narrow && rooms;
    _sidebar->setVisible(!_narrow || _roomsShown);
    _main->setVisible(!_roomsShown);
    _roomsButton->setVisible(_narrow && !_roomsShown);
    if (!_roomsShown) {
        markReadIfSeen();
    }
}

void ChatWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        markReadIfSeen();
        if (isActiveWindow()) {
            askFriends();
        }
    }
}

void ChatWindow::askFriends(bool now) {
    auto friends = DependencyManager::get<FriendsService>();
    qint64 time = QDateTime::currentMSecsSinceEpoch();
    if (friends && (now || time - _friendsAskedAt > FRIENDS_FRESH_MS)) {
        _friendsAskedAt = time;
        friends->refresh();
    }
}

QString ChatWindow::serverElsewhere(const QString& userId) const {
    // (Local Chat's senders, "@username:", name no server: never marked)
    auto service = DependencyManager::get<ChatService>();
    return service ? service->serverElsewhere(userId) : QString();
}

QString ChatWindow::serverMarkHtml(const QString& server, int pixelSize) {
    if (server.isEmpty()) {
        return QString();
    }
    // named by the server itself (its bytes in hex, so the name reads back the same), never two servers to one picture
    QUrl source("servermark:" + QString::number(pixelSize) + "-" + QString::fromLatin1(server.toUtf8().toHex()));
    if (!_resources.contains(source)) {
        _timeline->document()->addResource(QTextDocument::ImageResource, source,
                                           serverMarkImage(server, pixelSize, devicePixelRatioF()));
        _resources.insert(source);
    }
    QSize size = serverMarkSize(shownServer(server), pixelSize).toSize();
    return "<img src=\"" + source.toString().toHtmlEscaped() + "\" width=\"" + QString::number(size.width()) +
           "\" height=\"" + QString::number(size.height()) + "\" align=\"middle\" title=\"" +
           ("On " + server + ", another Matrix server, not Darkride").toHtmlEscaped() + "\">";
}

QString ChatWindow::inviterName(const QJsonObject& room) const {
    QString name = room.value("inviter_name").toString();
    QString inviter = room.value("inviter").toString();
    return !name.isEmpty() ? name : !inviter.isEmpty() ? localpartOf(inviter) : room.value("name").toString();
}

void ChatWindow::showPersonMenu(const QString& userId, const QString& name, const QPoint& where, const QString& invite) {
    auto service = DependencyManager::get<ChatService>();
    QString server = serverElsewhere(userId);
    if (!service || server.isEmpty()) {
        return;
    }
    QMenu* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    // who they are, in words no name can change: their whole id, and that it isn't a Darkride account
    QString shortName = name.size() > 40 ? name.left(40) + QString::fromUtf8("\u2026") : name;
    menu->addAction(menuText(shortName + " · " + server))->setEnabled(false);
    menu->addAction("Another Matrix server, not a Darkride account")->setEnabled(false);
    menu->addSeparator();
    connect(menu->addAction(service->isIgnored(userId) ? "Unblock" : "Block"), &QAction::triggered, this,
            [this, userId, name, invite] { blockElsewhere(userId, name, invite); });
    connect(menu->addAction("Copy User ID"), &QAction::triggered, this, [userId] {
        QApplication::clipboard()->setText(userId);
    });
    menu->popup(where);
}

void ChatWindow::blockElsewhere(const QString& userId, const QString& name, const QString& invite) {
    auto service = DependencyManager::get<ChatService>();
    QString server = serverElsewhere(userId);
    if (!service || server.isEmpty()) {
        return;
    }
    if (service->isIgnored(userId)) {
        service->unignoreUser(userId);
        return;
    }
    // Darkride's alert (ui/Popup.h, plain text): Cancel on the left, Block red on the right
    popup::Alert question(popup::appIcon(), "Block " + name + " · " + server + "?",
                          "You won't see their messages or invites anymore.", QString(),
                          { { "Cancel", popup::Role::Cancel }, { "Block", popup::Role::Destructive } }, this);
    question.exec();
    if (question.answer() != 1) {
        return;
    }
    // an invite from them is declined too
    if (!invite.isEmpty()) {
        service->leave(invite);
    }
    service->ignoreUser(userId);
}

void ChatWindow::updateBlocked() {
    // their invites leave the list, their messages the conversation; Block becomes Unblock, and the Friends page's
    // Blocked tab follows
    if (!_rooms.isEmpty()) {
        updateRooms(_rooms);
    }
    if (!_friendsShown && !_room.isEmpty()) {
        showRoomPage();
        renderTimeline();
    }
    updateFriends();
}

QString ChatWindow::userIdFor(const QString& username) const {
    auto service = DependencyManager::get<ChatService>();
    QString me = service ? service->userId() : QString();
    return "@" + username.toLower() + ":" + me.mid(me.indexOf(':') + 1);
}

void ChatWindow::showFriendsPage() {
    _friendsShown = true;
    stopEditing();
    for (int i = 0; i < _roomList->count(); i++) {
        if (_roomList->item(i)->data(RoomIdRole).toString() == FRIENDS_ROW) {
            QSignalBlocker blocker(_roomList);
            _roomList->setCurrentRow(i);
        }
    }
    _roomTitle->setText("Friends");
    updateRoomTopic();   // no pin, no line, no here-line on the Friends page
    _roomServer->hide();
    _roomBlock->hide();
    _roomTitle->setCursor(Qt::ArrowCursor);
    _roomTitle->setToolTip(QString());
    _pages->setCurrentIndex(3);
    updateFriends();
    askFriends(true);
}

void ChatWindow::setFriendsTab(const QString& tab) {
    _friendsTab = tab;
    for (auto i = _friendsTabs.begin(); i != _friendsTabs.end(); i++) {
        i.value()->setChecked(i.key() == tab);
    }
    _addFriendNote->clear();
    _addFriendNote->hide();
    updateFriends();
    if (tab == "add") {
        _addFriendName->setFocus();
    }
}

void ChatWindow::updateFriends() {
    auto friends = DependencyManager::get<FriendsService>();
    QJsonArray incoming = friends ? friends->incoming() : QJsonArray();
    // the requests waiting for you: the sidebar row's count and the Pending tab's
    for (int i = 0; i < _roomList->count(); i++) {
        if (_roomList->item(i)->data(RoomIdRole).toString() == FRIENDS_ROW) {
            _roomList->item(i)->setData(RoomNotificationsRole, incoming.size());
        }
    }
    _friendsTabs.value("pending")->setText(incoming.isEmpty() ? QString("Pending") : QString("Pending (%1)").arg(incoming.size()));
    // people on other Matrix servers you blocked (Darkride accounts are blocked in the app, not listed here)
    QStringList blocked;
    if (auto service = DependencyManager::get<ChatService>()) {
        for (const QString& userId : service->ignored()) {
            if (!service->serverElsewhere(userId).isEmpty()) {
                blocked.append(userId);
            }
        }
    }
    _friendsTabs.value("blocked")->setVisible(!blocked.isEmpty() || _friendsTab == "blocked");
    if (!_friendsShown || !friends) {
        return;
    }
    _friendsList->clear();
    if (_friendsTab == "add") {
        _friendsPages->setCurrentIndex(1);
        return;
    }
    _friendsPages->setCurrentIndex(0);

    auto button = [](const QString& text, const QString& name = "ChatRowButton") {
        auto b = new QPushButton(text);
        b->setObjectName(name);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto heading = [this](const QString& text) {
        auto label = new QLabel(text);
        label->setTextFormat(Qt::PlainText);
        label->setObjectName("ChatFriendsHeading");
        label->setContentsMargins(16, 8, 16, 4);
        auto item = new QListWidgetItem(_friendsList);
        item->setFlags(Qt::NoItemFlags);
        item->setSizeHint(QSize(0, 32));
        _friendsList->setItemWidget(item, label);
    };
    QString empty;
    if (_friendsTab == "online" || _friendsTab == "all") {
        QList<QJsonObject> shown;
        for (const QJsonValue& value : friends->friends()) {
            if (_friendsTab == "all" || value.toObject().value("online").toBool()) {
                shown.append(value.toObject());
            }
        }
        if (!shown.isEmpty()) {
            heading(QString("%1 — %2").arg(_friendsTab == "online" ? "ONLINE" : "ALL FRIENDS").arg(shown.size()));
        }
        for (const QJsonObject& person : shown) {
            QString username = person.value("username").toString();
            bool online = person.value("online").toBool();
            QJsonObject location = person.value("location").toObject();
            QString world = location.value("name").toString();
            // the metaverse gives where they are only when you could join them there (F4), as People says it; a
            // friend in the other version's copy of the worlds (the 1.1 beta beside 1.0) is said to be there instead
            QString otherVersion = person.value("otherVersion").toString();
            QString status = !online                  ? "Offline"
                             : !location.isEmpty()     ? "In " + world
                             : otherVersion == "older" ? "On an older version of Darkride"
                             : otherVersion == "newer" ? "On the Darkride beta"
                                                       : "In a private world";
            QList<QPushButton*> buttons;
            auto message = button("Message");
            connect(message, &QPushButton::clicked, this, [this, username] { messageFriend(username); });
            buttons.append(message);
            if (online && !location.isEmpty()) {
                // to where they are: the metaverse checks again that they let you (AddressManager::goToUser)
                auto join = button("Join", "ChatRowAccept");
                connect(join, &QPushButton::clicked, this, [username] {
                    DependencyManager::get<AddressManager>()->goToUser(username);
                });
                buttons.append(join);
            }
            auto more = button("…");
            connect(more, &QPushButton::clicked, this, [this, more, username] {
                QMenu* menu = new QMenu(this);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                connect(menu->addAction("Remove Friend"), &QAction::triggered, this, [this, username] {
                    popup::Alert question(popup::appIcon(), QString("Remove %1 as a friend?").arg(username), QString(),
                                          QString(), { { "Cancel", popup::Role::Cancel },
                                                       { "Remove Friend", popup::Role::Destructive } }, this);
                    question.exec();
                    auto friends = DependencyManager::get<FriendsService>();
                    if (question.answer() == 1 && friends) {
                        friends->remove(username);
                    }
                });
                menu->popup(more->mapToGlobal(QPoint(0, more->height())));
            });
            buttons.append(more);
            addFriendRow(username, status, buttons, !online);
        }
        if (shown.isEmpty()) {
            empty = _friendsTab == "online" && !friends->friends().isEmpty()
                        ? "None of your friends are online right now."
                        : "No friends here yet. Add some with their Darkride username.";
        }
    } else if (_friendsTab == "blocked") {
        if (!blocked.isEmpty()) {
            heading(QString("BLOCKED ON OTHER SERVERS — %1").arg(blocked.size()));
        }
        for (const QString& userId : blocked) {
            addBlockedRow(userId);
        }
        if (blocked.isEmpty()) {
            empty = "No one on another Matrix server is blocked. Darkride accounts are blocked in the app.";
        }
    } else {
        QJsonArray outgoing = friends->outgoing();
        if (!incoming.isEmpty() || !outgoing.isEmpty()) {
            heading(QString("PENDING — %1").arg(incoming.size() + outgoing.size()));
        }
        for (const QJsonValue& value : incoming) {
            QString username = value.toObject().value("username").toString();
            auto accept = button("Accept", "ChatRowAccept");
            connect(accept, &QPushButton::clicked, this, [username] {
                DependencyManager::get<FriendsService>()->accept(username);
            });
            auto decline = button("Decline");
            connect(decline, &QPushButton::clicked, this, [username] {
                DependencyManager::get<FriendsService>()->decline(username);
            });
            addFriendRow(username, "Wants to be your friend", { accept, decline });
        }
        for (const QJsonValue& value : outgoing) {
            QString username = value.toObject().value("username").toString();
            auto cancel = button("Cancel");
            connect(cancel, &QPushButton::clicked, this, [username] {
                DependencyManager::get<FriendsService>()->withdraw(username);
            });
            addFriendRow(username, "Friend request sent", { cancel });
        }
        if (incoming.isEmpty() && outgoing.isEmpty()) {
            empty = "No friend requests waiting.";
        }
    }
    if (!friends->error().isEmpty()) {
        empty = friends->error();
    }
    _friendsEmpty->setText(empty);
    _friendsEmpty->setVisible(!empty.isEmpty());
    _friendsList->setVisible(_friendsList->count() > 0);
}

void ChatWindow::addFriendRow(const QString& username, const QString& status, const QList<QPushButton*>& buttons,
                              bool dimmed) {
    // their picture: the one their direct message shows, if you have one with them
    QString userId = userIdFor(username);
    QString mxc;
    for (const QJsonValue& value : _rooms) {
        QJsonObject room = value.toObject();
        if (room.value("dm_user").toString() == userId) {
            mxc = room.value("avatar").toString();
        }
    }
    auto row = new QWidget();
    auto layout = new QHBoxLayout(row);
    layout->setContentsMargins(16, 6, 16, 6);
    layout->setSpacing(10);
    auto picture = new QLabel(row);
    picture->setFixedSize(32, 32);
    picture->setPixmap(QPixmap::fromImage(roundAvatar(userId, username, mxc, 32)));
    if (dimmed) {
        auto faded = new QGraphicsOpacityEffect(picture);
        faded->setOpacity(0.5);
        picture->setGraphicsEffect(faded);
    }
    layout->addWidget(picture);
    auto text = new QVBoxLayout();
    text->setSpacing(0);
    auto name = new QLabel(username, row);
    name->setObjectName("ChatFriendName");
    name->setTextFormat(Qt::PlainText);
    // the name and the picture show their card
    for (QLabel* label : { picture, name }) {
        label->setProperty("profileUser", username);
        label->setCursor(Qt::PointingHandCursor);
        label->setToolTip("Show " + username + "'s profile");
        label->installEventFilter(this);
    }
    auto line = new QLabel(status, row);
    line->setObjectName("ChatFriendStatus");
    line->setTextFormat(Qt::PlainText);
    text->addWidget(name);
    text->addWidget(line);
    layout->addLayout(text, 1);
    for (QPushButton* b : buttons) {
        b->setParent(row);
        layout->addWidget(b);
    }
    auto item = new QListWidgetItem(_friendsList);
    item->setFlags(Qt::ItemIsEnabled);
    item->setSizeHint(QSize(0, 52));
    _friendsList->setItemWidget(item, row);
}

void ChatWindow::addBlockedRow(const QString& userId) {
    // their whole Matrix id (they have no Darkride username), their server's mark under it, and Unblock
    auto row = new QWidget();
    auto layout = new QHBoxLayout(row);
    layout->setContentsMargins(16, 6, 16, 6);
    layout->setSpacing(10);
    auto picture = new QLabel(row);
    picture->setFixedSize(32, 32);
    picture->setPixmap(QPixmap::fromImage(roundAvatar(userId, localpartOf(userId), QString(), 32)));
    layout->addWidget(picture);
    auto text = new QVBoxLayout();
    text->setSpacing(2);
    auto name = new QLabel(userId, row);
    name->setObjectName("ChatFriendName");
    name->setTextFormat(Qt::PlainText);
    auto mark = new QLabel(row);
    QString server = userId.mid(userId.indexOf(':') + 1);
    mark->setPixmap(QPixmap::fromImage(serverMarkImage(server, 11, devicePixelRatioF())));
    mark->setToolTip(plainToolTip("On " + server + ", another Matrix server, not Darkride"));
    text->addWidget(name);
    text->addWidget(mark);
    layout->addLayout(text, 1);
    auto unblock = new QPushButton("Unblock", row);
    unblock->setObjectName("ChatRowButton");
    unblock->setCursor(Qt::PointingHandCursor);
    connect(unblock, &QPushButton::clicked, this, [userId, unblock] {
        unblock->setEnabled(false);
        if (auto service = DependencyManager::get<ChatService>()) {
            service->unignoreUser(userId);
        }
    });
    layout->addWidget(unblock);
    auto item = new QListWidgetItem(_friendsList);
    item->setFlags(Qt::ItemIsEnabled);
    item->setSizeHint(QSize(0, 56));
    _friendsList->setItemWidget(item, row);
}

void ChatWindow::messageFriend(const QString& username) {
    QString userId = userIdFor(username);
    for (const QJsonValue& value : _rooms) {
        QJsonObject room = value.toObject();
        if (room.value("dm").toBool() && room.value("dm_user").toString() == userId) {
            selectRoom(room.value("id").toString());
            return;
        }
    }
    auto service = DependencyManager::get<ChatService>();
    if (!service || service->state() != ChatService::State::Ready) {
        return;
    }
    _dmWanted = userId;
    _addFriendNote->setText("Starting a conversation with " + username + "…");
    _addFriendNote->show();
    service->createDm(userId);
}

void ChatWindow::openDirectMessage(const QString& username) {
    // in VR, on the tablet: a headset draws no panels
    if (qApp->isHMDMode() && ChatTabletPage::get()) {
        ChatTabletPage::get()->openDirectMessage(username);
        return;
    }
    DependencyManager::get<Panels>()->open("Chat");
    ChatWindow* chat = content();
    auto service = DependencyManager::get<ChatService>();
    auto state = service ? service->state() : ChatService::State::SignedOut;
    // signed out, or turned away: chat says why, and nothing waits to open later
    chat->_dmWantedUser = state == ChatService::State::Ready || state == ChatService::State::SigningIn ? username
                                                                                                       : QString();
    chat->openWantedDm();
}

void ChatWindow::openWantedDm() {
    auto service = DependencyManager::get<ChatService>();
    if (_dmWantedUser.isEmpty() || !service || service->state() != ChatService::State::Ready) {
        return;
    }
    QString username = _dmWantedUser;
    _dmWantedUser.clear();
    messageFriend(username);
}

void ChatWindow::showProfile(const QString& username) {
    // by name, as scripts call it, so chat builds with or without the People side (editor-ui's friends-ui)
    if (!QMetaObject::invokeMethod(DependencyManager::get<Panels>().data(), "showProfile", Q_ARG(QString, username))) {
        qCWarning(interfaceapp) << "chat: People can't show profiles in this build";
    }
}

void ChatWindow::sendFriendRequest() {
    QString username = _addFriendName->text().trimmed();
    if (username.startsWith('@')) {
        username.remove(0, 1);
    }
    auto friends = DependencyManager::get<FriendsService>();
    if (username.isEmpty() || !friends) {
        return;
    }
    _addFriendNote->setText("Sending…");
    _addFriendNote->show();
    friends->ask(username);
}

void ChatWindow::showAvailabilityMenu() {
    auto friends = DependencyManager::get<FriendsService>();
    if (!friends || !DependencyManager::get<AccountManager>()->isLoggedIn()) {
        return;
    }
    QMenu* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    // the same words as Settings' (Friends.availability, F3)
    menu->addAction("Who sees you're online, and where")->setEnabled(false);
    static const QList<QPair<QString, QString>> CHOICES { { "all", "Everyone" }, { "friends", "Friends" },
                                                          { "none", "No one" } };
    for (const auto& choice : CHOICES) {
        QAction* action = menu->addAction(choice.second);
        action->setCheckable(true);
        action->setChecked(friends->availability() == choice.first);
        QString value = choice.first;
        connect(action, &QAction::triggered, this, [value] {
            DependencyManager::get<FriendsService>()->setAvailability(value);
        });
    }
    menu->popup(_me->mapToGlobal(QPoint(8, -menu->sizeHint().height())));
}

void ChatWindow::applyColours() {
    // the skin on (PanelTheme carries it; empty when none is) puts its colours in the chat's places, where it has them
    auto theme = DependencyManager::get<PanelTheme>();
    QVariantMap skin = theme ? theme->getSkin() : QVariantMap();
    QVariantMap skinColours = skin.value("colors").toMap();
    for (const auto& colour : COLOURS) {
        QColor skinColour(skinColours.value(colour.skin).toString());
        *colour.colour = skinColour.isValid() ? skinColour : QColor(colour.own);
    }

    // the chat's own areas, in either look
    QString sheet = QString(R"(
        #DarkrideChat { background: %1; }
        #ChatSidebar { background: %2; }
        #ChatSidebarHead, #ChatRoomHead { border-bottom: 1px solid rgba(0, 0, 0, 0.35); }
        #ChatSidebarHead, #ChatRoomTitle { color: %3; font-size: 15px; font-weight: 500; padding: 0 16px; }
        #ChatRoomTopic { color: %4; font-size: 13px; }
        #ChatRoomPin { padding-left: 16px; }
        #ChatRoomTitle[local="true"] { padding: 0 8px; }
        #ChatRoomTopic[local="true"] {
            border-left: 1px solid rgba(255, 255, 255, 0.16); padding-left: 12px; margin-left: 4px;
        }
        QToolButton#ChatRoomsButton {
            background: transparent; color: %3; border: none; font-size: 26px; padding: 0 0 4px 12px;
        }
        QToolButton#ChatRoomsButton:hover { color: %7; }
        #ChatRooms { background: %2; border: none; outline: 0; }
        #ChatMe { background: %8; }
        #ChatMeName { color: %3; font-size: 14px; font-weight: 500; }
        #ChatMeStatus { color: %4; font-size: 12px; }
        #ChatState { color: %4; font-size: 15px; }
        #ChatTimeline { background: %1; border: none; }
        #ChatComposer {
            background: %5; color: %3; border: none; border-radius: 8px; padding: 8px 12px; font-size: 15px;
            selection-background-color: %6;
        }
        #ChatComposerNote { color: %4; font-size: 12px; }
        #ChatFriends { background: %1; border: none; outline: 0; }
        #ChatFriendName { color: %3; font-size: 15px; font-weight: 500; }
        #ChatFriendStatus { color: %4; font-size: 12px; }
        #ChatFriendsHeading { color: %4; font-size: 12px; font-weight: 600; }
        #ChatFriendsNote { color: %4; font-size: 13px; }
        #ChatAddFriendTitle { color: %3; font-size: 16px; font-weight: 600; }
        QPushButton#ChatTab { background: transparent; color: %4; padding: 4px 10px; }
        QPushButton#ChatTab:hover { background: rgba(255, 255, 255, 0.06); color: %3; }
        QPushButton#ChatTab:checked { background: %6; color: %3; }
        QPushButton#ChatRowButton { background: %5; color: %3; padding: 6px 12px; }
        QPushButton#ChatRowButton:hover { background: %6; }
        QToolButton#ChatQuickReaction {
            background: %5; border: none; border-radius: 4px; font-size: 20px; min-width: 34px; min-height: 34px;
        }
        QToolButton#ChatQuickReaction:hover { background: %6; }
    )")
                        .arg(COLOUR_PAGE.name(), COLOUR_SIDEBAR.name(), COLOUR_TEXT.name(), COLOUR_MUTED.name(),
                             COLOUR_SURFACE.name(), COLOUR_SELECTION.name(), COLOUR_CYAN.name(), COLOUR_RAIL.name());
    // Darkride's own buttons, menus, fields and scroll bars; under a skin, its frames draw them (Skins' style sheet)
    if (skin.isEmpty()) {
        sheet += QString(R"(
        QPushButton {
            background: %5; color: #091023; border: none; border-radius: 4px; padding: 7px 16px; font-weight: 500;
        }
        QPushButton:hover { background: #33c0ff; }
        QPushButton#ChatDecline { background: %4; color: %2; }
        QPushButton#ChatAddTab { background: #248046; color: white; padding: 4px 10px; }
        QPushButton#ChatAddTab:checked { background: transparent; color: %6; }
        QPushButton#ChatRowAccept { background: #248046; color: white; padding: 6px 12px; }
        QMenu { background: %1; color: %2; border: 1px solid rgba(0, 0, 0, 0.5); padding: 6px; font-size: 14px; }
        QMenu::item { padding: 6px 28px 6px 10px; border-radius: 3px; }
        QMenu::item:selected { background: %5; color: #091023; }
        QMenu::item:disabled { color: %3; }
        QMenu::separator { height: 1px; background: rgba(255, 255, 255, 0.08); margin: 4px 6px; }
        QLineEdit#ChatAddFriendName {
            background: %1; color: %2; border: 1px solid rgba(0, 0, 0, 0.5); border-radius: 8px; padding: 10px 12px;
            font-size: 15px; selection-background-color: %7;
        }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
        QScrollBar::handle:vertical { background: %8; border-radius: 4px; min-height: 30px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    )")
                     .arg(COLOUR_RAIL.name(), COLOUR_TEXT.name(), COLOUR_MUTED.name(), COLOUR_SURFACE.name(),
                          COLOUR_CYAN.name(), COLOUR_GREEN.name(), COLOUR_SELECTION.name(), COLOUR_SIDEBAR.name());
    }
    setStyleSheet(sheet);

    // the conversation and the rooms are drawn with the colours themselves
    if (_timeline) {
        _timeline->document()->setDefaultStyleSheet(QString("a { color: %1; text-decoration: none; } body { color: %2; }")
                                                         .arg(COLOUR_CYAN.name(), COLOUR_TEXT.name()));
        if (!_items.isEmpty()) {
            renderTimeline();
        }
    }
    if (_roomList) {
        _roomList->viewport()->update();
    }
}
