//
//  CollisionBaker.h
//  interface/src/editor
//
//  Makes a Model entity driveable: bakes its collision file (model-networking/CollisionBake.h, hfm/CollisionFile.h)
//  from the loaded model on a worker thread, saves it to the builder's My Files under "/collision", named by its
//  content's SHA-256, and records its address on the entity with one undoable edit. The world's physics server reads
//  that file, and only while the shape is the static mesh and the entity is not dynamic.
//
//  A bake starts only from the builder's own action in Build mode (the Inspector, the Build menu): this object is not
//  given to scripts, and an edit that arrives from elsewhere, an undo or a redo never starts one. One bake runs at a
//  time; the rest wait their turn. An earlier file is never deleted: another world, a copy or an undo may name it.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionBaker_h
#define hifi_CollisionBaker_h

#include <memory>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <DependencyManager.h>
#include <EntityItem.h>

class CollisionBaker : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    CollisionBaker();

    // what the Inspector says under Collision Shape
    enum class State {
        NotApplicable,  // not a Model, or its shape is not the static mesh, or it is dynamic: no line
        Driveable,      // its collision file is recorded
        NotYet,         // none recorded
        Working         // being made, or waiting its turn
    };
    State state(const QUuid& entityID) const;
    // why the entity can't be baked now, in plain words for the builder; empty when it can
    QString refusal(const QUuid& entityID) const;

    // Bakes the entity's collision file, behind a bake under way. The builder's own action only (see above).
    void bake(const QUuid& entityID);
    bool isBusy() const { return _job != nullptr || !_pending.empty(); }
    // the bake under way: the entity and how far the upload is (0 to 100; 0 while the file is made)
    QUuid working() const { return _job ? _job->id : QUuid(); }
    int percent() const { return _job ? _job->percent : 0; }

signals:
    // a bake started, moved on or ended: the Inspector's line is read again
    void changed(const QUuid& entityID);
    // words: plain words for the builder, the reason when not ok
    void finished(const QUuid& entityID, bool ok, const QString& words);

private:
    struct Job {
        QUuid id;
        QString modelURL;       // the model the file is made from: a change under the bake drops it
        int percent { 0 };
        int waits { 0 };        // how often it has waited for the model to load already
        QElapsedTimer clock;
    };
    // what the worker hands back
    struct Baked {
        QByteArray bytes;       // empty: error says why
        QString error;
        int triangles { 0 };
    };

    void start(const QUuid& entityID);
    // checks the entity and its model and sets the worker off; waits a while for a model still loading
    void begin();
    void made(const QUuid& entityID, const Baked& baked);
    void upload(const QByteArray& bytes, const QString& fileName);
    void record(const QString& url);
    void finish(bool ok, const QString& words);
    bool isQueued(const QUuid& entityID) const;

    std::unique_ptr<Job> _job;
    std::vector<QUuid> _pending;
};

#endif // hifi_CollisionBaker_h
