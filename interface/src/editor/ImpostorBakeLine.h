//
//  ImpostorBakeLine.h
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What Build mode says when impostor bakes end (ImpostorBaker::baked): the status bar's line and its tooltip for one
//  bake and for a whole-world bake's count, and the Inspector's Impostor section's line. The baker's own reasons become
//  mary's words (team/mary VULKAN-WORDS draft 44 and its impostor-bake lines); the log keeps the baker's. Apart from the Editor
//  so it can be tested alone (tests/impostor-bake-line).
//

#ifndef hifi_ImpostorBakeLine_h
#define hifi_ImpostorBakeLine_h

#include <QtCore/QString>

namespace impostorbakeline {

struct Line {
    QString text;           // one sentence
    QString tooltip;        // why and what next; empty: the line is its own tooltip
    bool clears { false };  // true: a success, which leaves the bar after a while; a failure stays
};

// A model's name as a sentence shows it: in curly quotes, as anyone can choose it (mary's VOICE: “Lamp”, a double quote
// inside as ', longer than 40 characters cut in the middle with one …); a model without a name is "a model".
QString quotedName(const QString& name);

// One bake on its own (Build > Bake Impostor, the Inspector's Bake): "this impostor", as both act on the selection.
// A bake that made its card and uploaded it says so and clears; a failure, or a card only on this computer, stays.
// `uploadError` is baked()'s: empty when the pictures reached My Files.
Line forOne(bool ok, const QString& bakerMessage, const QString& uploadError);

// With a graphics backend that can't bake (Vulkan, for now; ImpostorBaker::canBakeNow): said up front, before any bake
// and never after a wait or inside a count (mary, VULKAN-WORDS draft 44).
Line forBackendRefusal();

// A whole-world bake (Build > Bake All Impostors): each result is added as it comes, the line once all are in.
struct Tally {
    int failed { 0 };       // made no card
    int localOnly { 0 };    // made a card that is only on this computer (its upload failed)
    QString firstFailedName;
    QString firstFailure;   // the baker's own words
    QString firstUploadError;

    // `name`: the entity's name when its bake ended (empty once it is gone); `uploadError` as baked() gives it
    void add(const QString& name, bool ok, const QString& bakerMessage, const QString& uploadError);
    // `total`: how many bakes the count waited for
    Line line(int total) const;
};

}

#endif // hifi_ImpostorBakeLine_h
