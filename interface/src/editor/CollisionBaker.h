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
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <DependencyManager.h>
#include <EntityItem.h>
#include <hfm/CollisionFile.h>

class CollisionBaker : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    CollisionBaker();

    // what the Inspector says under Collision Shape
    enum class State {
        NotApplicable,  // not a Model, or its shape is not the static mesh, or it is dynamic: no line
        Driveable,      // its collision file is recorded
        Changed,        // recorded, but made from another model than the one shown, or by an earlier bake
        Gone,           // recorded, but the file was made private or deleted: the world can't fetch it any more
        NotYet,         // none recorded
        Working         // being made, or waiting its turn
    };
    State state(const QUuid& entityID) const;
    // Reads what state() and simplifiedWithin() go by for the entity: asks for its recorded file's header once (its
    // first 72 bytes; a file's name is its content, so a header is kept for good) and compares it with the model
    // shown once that has loaded. Cheap to call again; changed() says when there is news.
    void look(const QUuid& entityID);
    // how far a simplified shape may lie from the model's own at the entity's size, in metres; 0 when the file is the
    // model's own triangles or its header isn't known
    float simplifiedWithin(const QUuid& entityID) const;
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
    // fetches the saved file as the world's server will, signed out, and records it only if that reads the same file
    void checkReach(const QString& url);
    void record(const QString& url);
    void finish(bool ok, const QString& words);
    bool isQueued(const QUuid& entityID) const;
    void askHeader(const QString& url);

    std::unique_ptr<Job> _job;
    std::vector<QUuid> _pending;

    // what a recorded file was made from, by its address
    QHash<QString, hfm::collisionfile::Header> _headers;
    QSet<QString> _headersAsked;
    // files whose address answered "private or gone", with when (msecs since the epoch): asked again now and then,
    // since their owner can make them public again
    QHash<QString, qint64> _gone;
    // an entity's file against the model shown: compared once for each pair of addresses
    struct Compared {
        QString fileURL;
        QString modelURL;
        bool changed { false };
    };
    QHash<QUuid, Compared> _compared;
    QSet<QUuid> _comparing;   // on a worker now
};

#endif // hifi_CollisionBaker_h
