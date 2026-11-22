//
//  ShownName.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  A file's or a thing's name as a sentence of the app's own shows it: the name can come from a world, so it is made
//  one short plain line first, and stands in quotes. One function for every such sentence (the quit question, the
//  closing dialogs). The label that shows it is plain text all the same (popup's labels are).
//

#ifndef hifi_ShownName_h
#define hifi_ShownName_h

#include <QtCore/QString>

namespace shownname {

const int MAX_LENGTH = 40;   // in characters (code points), the ellipsis among them

// One plain line: control and line-break characters become a space, invisible ones go (Unicode's format characters:
// the direction overrides, the zero-width ones; private-use and unassigned ones too), runs of spaces become one, double quotes (straight, curly
// or a look-alike) become single ones, and
// a name over MAX_LENGTH keeps its start and its end around one ellipsis character ("a-very-long-scri…name.js").
QString plain(const QString& name);

// plain(), in curly quotes; "" for a name with nothing left to show
QString quoted(const QString& name);

// A script written into a thing's own field, which has no file name: "the script in “Cube”" ("the server script in
// “Cube”"); only the thing's name stands in the quotes, so they show where the world's text begins and ends. "a
// script" for a thing with no name to show.
QString scriptIn(const QString& thingName, bool serverScript);

}

#endif // hifi_ShownName_h
