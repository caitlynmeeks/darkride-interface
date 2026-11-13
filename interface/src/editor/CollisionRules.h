//
//  CollisionRules.h
//  interface/src/editor
//
//  The decisions and the sentences of "Vehicles can drive on this" (in the app's words, "drivable") (CollisionBaker.h, ui/DriveableEditor.h), apart
//  from the app so each can be checked alone: what an edit of a Model's shape, Dynamic or model does to its recorded
//  collision file, and what the Inspector's line and button say for each state.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionRules_h
#define hifi_CollisionRules_h

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QtGlobal>

#include <hfm/CollisionFile.h>

namespace collisionrules {

// what the Inspector says under Collision Shape
enum class State {
    NotApplicable,  // not a Model, or its shape is not the static mesh, or it is dynamic: no line
    Driveable,      // its collision file is recorded
    Changed,        // recorded, but made from another model than the one shown, or by an earlier bake
    Gone,           // recorded, but the file was made private or deleted: the world can't fetch it any more
    Elsewhere,      // recorded, at an address the world's server doesn't read collision files from
    Custom,         // recorded and made from a Collision Model, which the entity no longer names
    NotYet,         // none recorded
    Working         // being made, or waiting its turn
};

// where a recorded collision file is
enum class Where { Unknown, MyFiles, WorldFiles };

// --- the Collision Model: a simpler model, made by hand, to bake the collision file from instead of the model shown

// its address is the entry "collisionModel" of the entity's user data
const char* const COLLISION_MODEL_ENTRY = "collisionModel";
inline QString collisionModelOf(const QString& userData) {
    return QJsonDocument::fromJson(userData.toUtf8()).object().value(QLatin1String(COLLISION_MODEL_ENTRY)).toString().trimmed();
}

// --- an edit by the builder

// what the server reads a collision file by, and where its address sits (compoundShapeURL)
struct Shape {
    bool staticMesh { false };
    bool dynamic { false };
    QString modelURL;
    QString recorded;       // compoundShapeURL
    QString collisionModel; // the Collision Model's address, empty for none
};
enum class Edit { Shape, Dynamic, Model, CollisionModel };
struct Follows {
    bool drop { false };    // the recorded address is taken off in the same edit
    bool bake { false };    // the entity's collision file is made after it
};

// The file is read only while the shape is the static mesh and the Model is not dynamic; a dynamic model or the
// compound shape would read the same address as hulls. So an edit that leaves that state, or changes the model under
// it, takes a collision file's address off; an edit that enters it takes a compound shape's own address off and
// bakes; a change of model inside it bakes, and so does a change of the Collision Model (named, changed or taken
// off): the file is made from one of the two. was: the Model before the edit; the edit's own value in the four
// arguments after (only the one the edit names is read).
inline Follows follows(Edit edit, const Shape& was, bool staticMesh, bool dynamic, const QString& modelURL,
                       const QString& collisionModel = QString()) {
    Shape now = was;
    switch (edit) {
        case Edit::Shape: now.staticMesh = staticMesh; break;
        case Edit::Dynamic: now.dynamic = dynamic; break;
        case Edit::Model: now.modelURL = modelURL; break;
        case Edit::CollisionModel: now.collisionModel = collisionModel; break;
    }
    const bool read = now.staticMesh && !now.dynamic;
    const bool wasRead = was.staticMesh && !was.dynamic;
    const bool isCollisionFile = hfm::collisionfile::isFileName(QUrl(was.recorded).path());
    const bool modelChanged = now.modelURL != was.modelURL || now.collisionModel != was.collisionModel;
    Follows result;
    result.drop = !was.recorded.isEmpty()
        && (isCollisionFile ? (!read || modelChanged) : (read && edit == Edit::Shape));
    result.bake = read && (!wasRead || modelChanged) && !now.modelURL.isEmpty();
    return result;
}

// --- the Inspector's line and button

struct One {
    State state { State::NotApplicable };
    QString refusal;            // why it can't be baked now (CollisionBaker::refusal); empty when it can (read for
                                // NotYet and Driveable)
    QString lastProblem;        // what the last bake of it failed on, if it did
    bool underWay { false };    // Working: its bake is the one running (not waiting its turn)
    int percent { 0 };          // of the upload
    float simplifiedWithin { 0.0f };   // metres; 0 when the shape is the model's own
    Where where { Where::Unknown };    // Driveable: where the recorded file is
    bool modelIsPrivate { false };     // the model (or its Collision Model) is a private file of the builder's own
    bool fromCollisionModel { false }; // Driveable: the file was made from the Collision Model the entity names
    bool collisionModelWaits { false };// Changed: a Collision Model is named, but the file was made from the model shown
};

// A model (or Collision Model) loaded from the builder's own computer or home network: other visitors can't load it,
// and its shape would be saved where they can read it. Asked every time; count = how many such models.
inline QString localSourceQuestion(int count) {
    return count == 1 ? QStringLiteral("Save this model's collision file where visitors can read it?")
                      : QStringLiteral("Save the collision files of %1 models where visitors can read them?").arg(count);
}
inline QString localSourceExplanation(int count) {
    return count == 1
        ? QStringLiteral("This model, or its Collision Model, is on this computer or your home network. Its shape is "
                         "saved where anyone who visits this world can read it.")
        : QStringLiteral("These models, or their Collision Models, are on this computer or your home network. Their "
                         "shapes are saved where anyone who visits this world can read them.");
}
inline QString localSourceButton() {
    return QStringLiteral("Save");
}

// A collision file made from a Collision Model the entity no longer names (its user data entry was lost): a bake now
// would be made from the model shown and take the hand-made shape's place. Asked before; count = how many.
inline QString replaceCustomQuestion(int count) {
    return count == 1 ? QStringLiteral("Replace the shape from its old Collision Model?")
                      : QStringLiteral("Replace the old Collision Model shapes of %1 models?").arg(count);
}
inline QString replaceCustomExplanation(int count) {
    return count == 1
        ? QStringLiteral("Vehicles drive on a shape made from a Collision Model this model no longer uses. The new "
                         "shape is made from the model itself.")
        : QStringLiteral("Vehicles drive on shapes made from Collision Models these models no longer use. The new "
                         "shapes are made from the models themselves.");
}
inline QString replaceCustomButton() {
    return QStringLiteral("Replace");
}

// A model the builder keeps private, baked by a builder who can't write the world's files: its shape would become a
// public file in My Files. Asked once before; count = how many such models the press covers.
inline QString publicShapeQuestion(int count) {
    return count == 1 ? QStringLiteral("Save this model's collision file as public?")
                      : QStringLiteral("Save the collision files of %1 private models as public?").arg(count);
}
// which of a Model's files the builder keeps private; several Models: Both when they differ
enum class PrivateFile { Model, CollisionModel, Both };
// never "the model stays private" alone: an exact shape is the model's own geometry, without its textures. The last
// sentence names the file that is private.
inline QString publicShapeExplanation(int count, PrivateFile which = PrivateFile::Model) {
    if (count == 1) {
        return QStringLiteral("Vehicles need the world to read its shape, so the shape is saved as a public file in My Files. "
                              "Anyone who visits this world can get its address, and anyone with the address can read the "
                              "shape. ")
            + (which == PrivateFile::Model ? QStringLiteral("The model file, with its textures, stays private.")
               : which == PrivateFile::CollisionModel ? QStringLiteral("The Collision Model's file stays private.")
               : QStringLiteral("The model file, with its textures, and the Collision Model's file stay private."));
    }
    return QStringLiteral("Vehicles need the world to read their shapes, so the shapes are saved as public files in My "
                          "Files. Anyone who visits this world can get their addresses, and anyone with an address can "
                          "read that shape. ")
        + (which == PrivateFile::Model ? QStringLiteral("The model files, with their textures, stay private.")
           : which == PrivateFile::CollisionModel ? QStringLiteral("The Collision Models' files stay private.")
           : QStringLiteral("The model files, with their textures, and the Collision Models' files stay private."));
}
inline QString publicShapeButton() {
    return QStringLiteral("Save as Public");
}

// what the button and the Build menu's two items say they do, before the press
inline QString whatMakingDoes() {
    return QStringLiteral("Saves this model's collision shape where the world can read it");
}

// the button beside "Vehicles can drive on this.": the file is made afresh from the model as it is loaded now (a
// model saved again under the same address and of the same outer size is not seen as changed)
inline QString makeAgainButton() {
    return QStringLiteral("Make Again");
}
inline QString whatMakingAgainDoes() {
    return QStringLiteral("Makes the shape again from the model as it is now. Use it after you change the model.");
}

// --- a press

// Which Models a press makes a collision file for, as places in the lists. Those a bake would mend: nothing recorded
// yet, a file the model changed under, one made private or deleted, one the world can't read; a shape from a
// Collision Model no longer named only when the builder chose the Models (the press asks before it is replaced).
// When the builder chose the Models and none of them needs mending, those driven on already are made again. Never a
// Model that refuses, and never one driven on already when the press is for the whole world.
inline QList<int> pressTakes(const QList<State>& states, const QList<bool>& refused, bool chosen) {
    QList<int> mend, again;
    for (int i = 0; i < states.size(); ++i) {
        if (refused.value(i)) {
            continue;
        }
        switch (states[i]) {
            case State::NotYet:
            case State::Changed:
            case State::Gone:
            case State::Elsewhere: mend << i; break;
            case State::Custom: if (chosen) { mend << i; } break;
            case State::Driveable: if (chosen) { again << i; } break;
            default: break;
        }
    }
    return mend.isEmpty() ? again : mend;
}

inline QString sentence(const QString& words) {
    return words.endsWith('.') ? words : words + ".";
}

// a refusal (CollisionBaker::refusal: "it's locked") as the line that gives it; one that is a whole instruction
// ("Sign in to make this drivable") stands alone
inline QString refused(const QString& refusal) {
    return refusal.at(0).isUpper() ? sentence(refusal) : "Vehicles can't drive on this: " + sentence(refusal);
}

inline void words(const One& one, QString& line, QString& button) {
    line.clear();
    button.clear();
    switch (one.state) {
        case State::Driveable:
            line = one.fromCollisionModel ? "Vehicles can drive on this, using its Collision Model." : "Vehicles can drive on this.";
            // a shape simplified from a model too detailed: how closely it follows the model, at the entity's size
            if (one.simplifiedWithin > 0.0f) {
                line = QString(one.fromCollisionModel
                        ? "Vehicles can drive on this, using its Collision Model (simplified, within %1 mm at this size)."
                        : "Vehicles can drive on this (simplified, within %1 mm at this size).")
                    .arg(qMax(1, qRound(one.simplifiedWithin * 1000.0f)));
            }
            // where the shape file lives, and that it is public when the model is not
            if (one.where == Where::WorldFiles) {
                line += " Its collision file is in this world's files.";
            } else if (one.where == Where::MyFiles) {
                line += one.modelIsPrivate ? " Its collision file is public, in My Files." : " Its collision file is in My Files.";
            }
            if (one.refusal.isEmpty()) {
                button = makeAgainButton();
            }
            break;
        case State::Changed:
            line = !one.lastProblem.isEmpty() ? sentence(one.lastProblem)
                : one.collisionModelWaits ? QString("Its Collision Model isn't in use yet: vehicles still drive on the model's own shape.")
                : QString("The model changed: vehicles still drive on the old shape.");
            button = "Update";
            break;
        case State::Custom:
            // the press asks first (replaceCustomQuestion): it would put the model's own shape in the hand-made one's place
            line = one.lastProblem.isEmpty() ? QString("Vehicles still drive on its old Collision Model's shape.") : sentence(one.lastProblem);
            button = "Update";
            break;
        case State::Gone:
            // the world's server keeps the file it fetched until it next starts, so vehicles drive on for now
            line = one.lastProblem.isEmpty()
                ? QString("Its collision file is private or missing: vehicles will stop driving on this when the world restarts.")
                : sentence(one.lastProblem);
            button = "Update";
            break;
        case State::Elsewhere:
            line = one.lastProblem.isEmpty()
                ? QString("Vehicles can't drive on this: its collision file isn't in My Files or this world's files.")
                : sentence(one.lastProblem);
            button = "Update";
            break;
        case State::Working:
            if (!one.underWay) {
                line = "Waiting to start…";
            } else if (one.percent > 0) {
                line = QString("Making drivable… %1%").arg(one.percent);
            } else {
                line = "Making drivable…";
            }
            break;
        case State::NotYet:
            if (!one.refusal.isEmpty()) {
                // nothing a press would mend: the reason, no button
                line = refused(one.refusal);
            } else if (!one.lastProblem.isEmpty()) {
                line = sentence(one.lastProblem);
                button = "Make Drivable";
            } else {
                line = "Vehicles can't drive on this yet.";
                button = "Make Drivable";
            }
            break;
        default:
            break;
    }
}

// several selected: how many can be driven on, and one button for those a press would mend
struct Several {
    int total { 0 };
    int driveable { 0 };    // recorded: Driveable, Changed, Gone and Custom together
    int working { 0 };
    int canBake { 0 };      // NotYet with no refusal
    int changed { 0 };
    int gone { 0 };
    int again { 0 };        // Driveable with no refusal; only "any" is read (the caller may stop asking after one)
    int custom { 0 };

    void count(State state, bool refused) {
        total++;
        switch (state) {
            case State::Driveable: driveable++; again += refused ? 0 : 1; break;
            case State::Custom: driveable++; custom++; break;
            case State::Changed: driveable++; changed++; break;
            case State::Gone: driveable++; gone++; break;
            case State::Working: working++; break;
            case State::Elsewhere:   // as good as none
            case State::NotYet: canBake += refused ? 0 : 1; break;
            default: break;
        }
    }
};

inline void words(const Several& several, QString& line, QString& button) {
    line.clear();
    button.clear();
    if (several.working > 0) {
        line = QString("Making drivable… %1 to go").arg(several.working);
        return;
    }
    // one fact is a sentence; more are joined by middle dots
    line = QString("Vehicles can drive on %1 of these %2").arg(several.driveable).arg(several.total);
    if (several.changed == 0 && several.gone == 0) {
        line += ".";
    }
    if (several.changed > 0) {
        line += QString(" · %1 changed since").arg(several.changed);
    }
    if (several.gone > 0) {
        line += QString(several.gone == 1 ? " · %1 has a private or missing collision file"
                                          : " · %1 have a private or missing collision file").arg(several.gone);
    }
    // nothing to mend: those driven on already can be made again, but one press over several never replaces a shape
    // from a Collision Model no longer named (pressTakes would take it)
    button = several.canBake > 0 ? QString("Make Drivable") : several.changed + several.gone > 0 ? QString("Update")
        : several.again > 0 && several.custom == 0 ? makeAgainButton() : QString();
}

}   // namespace collisionrules

#endif // hifi_CollisionRules_h
