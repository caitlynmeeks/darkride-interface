//
//  ImpostorBakeLine.cpp
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ImpostorBakeLine.h"

#include <QtCore/QStringList>

namespace impostorbakeline {

namespace {

const QString UPLOAD_FAILED_MARK = QStringLiteral(" (upload failed: ");   // ImpostorBaker::writeEntry's ok message
const int MAX_NAME_CHARACTERS = 40;   // VOICE: a longer name is cut in the middle, so its ending stays; the log has it whole

struct Reason {
    QString words;   // after "Couldn't bake <name>: ", no full stop; empty: a reason with no words of its own
    QString next;    // what to do, or the baker's own text as the detail; a whole sentence, or empty
};

// the baker's reasons (ImpostorBaker.cpp, finish(false, ...)) in mary's words (11-30)
Reason bakeReason(const QString& bakerMessage) {
    if (bakerMessage == QLatin1String("no such entity")) {
        return { QStringLiteral("it's no longer in this world"), QString() };
    }
    if (bakerMessage == QLatin1String("no loaded model on the entity or under it")) {
        return { QStringLiteral("its model hasn't loaded"), QStringLiteral("Wait until you can see it, then bake again.") };
    }
    if (bakerMessage == QLatin1String("the model has no size")) {
        return { QStringLiteral("its model has no size"), QStringLiteral("Check its size in the Inspector, then bake again.") };
    }
    if (bakerMessage == QLatin1String("timed out waiting for the frames")) {
        return { QStringLiteral("its pictures didn't come back in time"), QStringLiteral("Bake again.") };
    }
    if (bakerMessage.startsWith(QLatin1String("could not write "))) {
        // the path stays in the log
        return { QStringLiteral("its pictures couldn't be saved on this computer"),
                 QStringLiteral("Check this computer has free space, then bake again.") };
    }
    if (bakerMessage == QLatin1String("the entity went away")) {
        return { QStringLiteral("it was deleted while baking"), QString() };
    }
    // a reason with no words of its own yet: never raw in the first line (mary); the baker's text is the detail
    QString detail = bakerMessage.trimmed();
    while (detail.endsWith('.')) {
        detail.chop(1);
    }
    return { QString(), detail.isEmpty() ? QString() : QString("Details: %1.").arg(detail) };
}

// "Couldn't bake <what>: <reason>." or, with no words for the reason, "Couldn't bake <what>."
QString couldntBake(const QString& what, const Reason& reason) {
    return reason.words.isEmpty() ? QString("Couldn't bake %1.").arg(what)
                                  : QString("Couldn't bake %1: %2.").arg(what, reason.words);
}

enum class Upload { SignedOut, Full, NoAnswer };

// EditorUpload's errors: its own "you're signed out" (and "no access token"), the files API's message ("Storage is
// full", files.service.ts) or the network's
Upload uploadKind(const QString& error) {
    if (error == QLatin1String("you're signed out") || error == QLatin1String("no access token")) {
        return Upload::SignedOut;
    }
    if (error.contains(QLatin1String("full"), Qt::CaseInsensitive)) {
        return Upload::Full;
    }
    return Upload::NoAnswer;
}

QString uploadWords(Upload kind) {
    switch (kind) {
        case Upload::SignedOut:
            return QStringLiteral("you're signed out");
        case Upload::Full:
            return QStringLiteral("My Files is full");
        case Upload::NoAnswer:
        default:
            return QStringLiteral("My Files didn't answer");
    }
}

// what to do; `what`: empty ("bake again"), "it" or "them" ("bake them again")
QString uploadNext(Upload kind, const QString& what) {
    const QString bake = what.isEmpty() ? QStringLiteral("bake again") : QString("bake %1 again").arg(what);
    switch (kind) {
        case Upload::SignedOut:
            return QString("Sign in, then %1.").arg(bake);
        case Upload::Full:
            return QString("Make room in My Files, then %1.").arg(bake);
        case Upload::NoAnswer:
        default: {
            QString sentence = bake + QStringLiteral(" in a moment.");
            sentence[0] = sentence[0].toUpper();
            return sentence;
        }
    }
}

QString showOrShows(int count) {
    return count == 1 ? QStringLiteral("shows") : QStringLiteral("show");
}

QString impostors(int count) {
    return count == 1 ? QStringLiteral("1 impostor") : QString("%1 impostors").arg(count);
}

}

QString uploadErrorOf(const QString& bakerMessage) {
    const int at = bakerMessage.indexOf(UPLOAD_FAILED_MARK);
    if (at < 0 || !bakerMessage.endsWith(')')) {
        return QString();
    }
    const int start = at + UPLOAD_FAILED_MARK.size();
    return bakerMessage.mid(start, bakerMessage.size() - 1 - start);
}

QString quotedName(const QString& name) {
    QString shown = name.simplified();   // a line break or a run of spaces in a name shows as one space
    if (shown.isEmpty()) {
        return QStringLiteral("a model");
    }
    // a double quote inside shows as ' so the name can't close ours early (VOICE, security 11-21)
    shown.replace(QChar('"'), QChar('\''));
    shown.replace(QChar(0x201C), QChar('\''));
    shown.replace(QChar(0x201D), QChar('\''));
    if (shown.size() > MAX_NAME_CHARACTERS) {
        const int head = MAX_NAME_CHARACTERS / 2;          // 20 characters, the ellipsis, the last 19
        const int tail = MAX_NAME_CHARACTERS - head - 1;
        shown = shown.left(head).trimmed() + QChar(0x2026) + shown.right(tail).trimmed();
    }
    return QChar(0x201C) + shown + QChar(0x201D);
}

Line forOne(bool ok, const QString& bakerMessage) {
    Line line;
    if (ok) {
        const QString error = uploadErrorOf(bakerMessage);
        if (error.isEmpty()) {
            line.text = QStringLiteral("Impostor baked.");
            line.clears = true;
            return line;
        }
        // made, but not uploaded: not a success (mary's VOICE rule 4)
        const Upload kind = uploadKind(error);
        line.text = QString("Couldn't upload this impostor: %1.").arg(uploadWords(kind));
        line.tooltip = QStringLiteral("It shows only on this computer. ") + uploadNext(kind, QString());
        return line;
    }
    const Reason reason = bakeReason(bakerMessage);
    line.text = couldntBake(QStringLiteral("this impostor"), reason);
    if (!reason.next.isEmpty()) {
        line.tooltip = line.text + ' ' + reason.next;
    }
    return line;
}

void Tally::add(const QString& name, bool ok, const QString& bakerMessage) {
    if (!ok) {
        if (failed == 0) {
            firstFailedName = name;
            firstFailure = bakerMessage;
        }
        ++failed;
        return;
    }
    const QString error = uploadErrorOf(bakerMessage);
    if (!error.isEmpty()) {
        if (localOnly == 0) {
            firstUploadError = error;
        }
        ++localOnly;
    }
}

Line Tally::line(int total) const {
    Line line;
    const int clean = total - failed - localOnly;   // made and uploaded
    if (failed == 0 && localOnly == 0) {
        line.text = QString("Baked %1.").arg(impostors(total));
        line.clears = true;
        return line;
    }
    if (failed == 0) {
        const Upload kind = uploadKind(firstUploadError);
        QString shows = QString("%1 %2").arg(localOnly).arg(showOrShows(localOnly));
        if (localOnly == total) {
            shows = total == 1 ? QStringLiteral("it shows")
                  : total == 2 ? QStringLiteral("both show") : QStringLiteral("they all show");
        }
        const QString them = localOnly == 1 ? QStringLiteral("it") : QStringLiteral("them");
        line.text = QString("Baked %1, but %2 only on this computer.").arg(impostors(total), shows);
        line.tooltip = QString("Couldn't upload %1 to My Files: %2. %3").arg(them, uploadWords(kind), uploadNext(kind, them));
        return line;
    }
    // leading with what went wrong: the first failure's model and reason; the log has every one
    const Reason reason = bakeReason(firstFailure);
    const QString first = couldntBake(quotedName(firstFailedName), reason);
    if (total == 1) {
        line.text = first;
        if (!reason.next.isEmpty()) {
            line.tooltip = first + ' ' + reason.next;
        }
        return line;
    }
    line.text = failed == total ? QString("None of the %1 impostors baked.").arg(total)
                                : QString("%1 of %2 impostors didn't bake.").arg(failed).arg(total);
    QStringList sentences { first };
    if (!reason.next.isEmpty()) {
        sentences << reason.next;
    }
    // the counts add up: "The other 2 baked. 1 more shows only on this computer" (2 + 1 + those that didn't bake); digits
    // even for one (VOICE)
    if (clean > 0) {
        sentences << QString("The other %1 baked.").arg(clean);
    }
    if (localOnly > 0) {
        sentences << QString("%1 more %2 only on this computer: %3.")
                         .arg(localOnly).arg(showOrShows(localOnly)).arg(uploadWords(uploadKind(firstUploadError)));
    }
    // at most three sentences (mary): the what-next (or the detail) goes first
    if (sentences.size() > 3 && !reason.next.isEmpty()) {
        sentences.removeAt(1);
    }
    line.tooltip = sentences.join(' ');
    return line;
}

}
