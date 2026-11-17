//
//  EntityClipboard.h
//  interface/src
//
//  The entities' clipboard: an entity tree of its own that scripts export entities to (as a JSON file), import a JSON
//  file or URL into, and paste into the world (the Clipboard scripting API; the editor's copy and paste go through it).
//  exportEntities() writes the given entities, or those within a cube, to a file with their positions relative to a
//  root; importEntities() reads a file or URL into the clipboard; pasteEntities() sends the clipboard's entities to the
//  world at a position; tree() is the clipboard itself, for its contents' dimensions. Application owns one, reached by
//  getEntityClipboard(); the Clipboard scripting interface hops to the main thread and calls it. These were
//  Application's _entityClipboard and its exportEntities, importEntities and pasteEntities (ARCHITECTURE.md §5.4 step
//  4, the fifth owner class).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_EntityClipboard_h
#define hifi_EntityClipboard_h

#include <QtCore/QString>
#include <QtCore/QUuid>
#include <QtCore/QVector>

#include <glm/glm.hpp>

#include <EntityItemID.h>
#include <EntityTree.h>

class EntityClipboard {
public:
    EntityClipboard();   // the tree made, with its root
    const EntityTreePointer& tree() const { return _tree; }   // the clipboard's own entity tree; null after shutdown()

    bool exportEntities(const QString& filename, const QVector<QUuid>& entityIDs, const glm::vec3* givenOffset = nullptr);
    bool exportEntities(const QString& filename, float x, float y, float z, float scale);   // the entities within the cube
    bool importEntities(const QString& url, const bool isObservable = true, const qint64 callerId = -1);
    // how many addresses the last import left out (each names a file on this computer, and the world isn't one here),
    // for the words its caller shows: the script's log, Build mode's status line
    int lastImportLeftOut() const { return _lastImportLeftOut; }
    QString leftOutWords(const QString& name) const;   // those words, plain, for a builder; empty when none
    QVector<EntityItemID> pasteEntities(const QString& entityHostType, float x, float y, float z);

    void shutdown();   // the tree emptied and released, before the octree processor terminates

private:
    EntityTreePointer _tree;
    int _lastImportLeftOut { 0 };
    // why the last import left addresses out: the world isn't a file here; the import came from a link into one that
    // is; or the strict network rule counts every world as remote
    enum class LeftOutWhy { WorldElsewhere, FromLink, Strict };
    LeftOutWhy _lastImportWhy { LeftOutWhy::WorldElsewhere };
};

#endif // hifi_EntityClipboard_h
