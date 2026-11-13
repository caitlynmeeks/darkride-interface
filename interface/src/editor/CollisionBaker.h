//
//  CollisionBaker.h
//  interface/src/editor
//
//  Makes a Model entity driveable: bakes its collision file (model-networking/CollisionBake.h, hfm/CollisionFile.h)
//  from the loaded model on a worker thread, saves it to the builder's My Files under "/collision" (signed out: to the
//  world's own files, where the world lets the builder write them), named by its content's SHA-256, and records its address on the entity with one undoable edit. The world's physics server reads
//  that file, and only while the shape is the static mesh and the entity is not dynamic.
//
//  A Model may name a Collision Model (the entry "collisionModel" of its user data: a simpler model made by hand in
//  the same scene, so the two share their coordinates). The file is then made from that model's triangles, set where
//  they were made against the model shown (collisionbake::bakeCollisionModel), and its header says so.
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
#include <QtCore/QStringList>
#include <QtCore/QUuid>

#include <DependencyManager.h>
#include <EntityItem.h>
#include <hfm/CollisionFile.h>
#include <model-networking/ModelCache.h>

#include "CollisionRules.h"

class CollisionBaker : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    CollisionBaker();

    // what the Inspector says under Collision Shape (CollisionRules.h)
    using State = collisionrules::State;
    State state(const QUuid& entityID) const;
    // Reads what state() and simplifiedWithin() go by for the entity: asks for its recorded file's header once (its
    // first 72 bytes; a file's name is its content, so a header is kept for good) and compares it with the model
    // shown once that has loaded. Cheap to call again; changed() says when there is news.
    void look(const QUuid& entityID);
    // how far a simplified shape may lie from the model's own at the entity's size, in metres; 0 when the file is the
    // model's own triangles or its header isn't known
    float simplifiedWithin(const QUuid& entityID) const;
    // the address of the entity's model, empty when it is no Model
    QString modelAddress(const QUuid& entityID) const;
    // the address of the entity's Collision Model, empty when it names none
    QString collisionModelAddress(const QUuid& entityID) const;
    // What the recorded file's header says against the entity's Collision Model entry (false while the header isn't
    // known): made from the Collision Model the entity names;
    bool fromCollisionModel(const QUuid& entityID) const;
    // made from a Collision Model the entity no longer names: a bake now takes the hand-made shape's place, so the
    // builder is asked first (Editor::startDriveableBakes);
    bool replacesCustomShape(const QUuid& entityID) const;
    // made from the model shown although a Collision Model is named
    bool collisionModelWaits(const QUuid& entityID) const;
    // why the entity can't be baked now, in plain words for the builder, to follow "Vehicles can't drive on this: "
    // (collisionrules::refused); empty when it can
    QString refusal(const QUuid& entityID) const;

    // Bakes the entity's collision file, behind a bake under way. The builder's own action only (see above).
    // toWorldFiles: saved to the world's own files also when the builder is signed in (a model the builder keeps
    // private, whose shape then never becomes a public file); it needs the right to write them (canWriteWorldFiles).
    // modelAddress, collisionModelAddress: the entity's two sources as the caller judged them (CollisionSource.h:
    // whether their shape may be saved without a question). The bake is made from these and no other: it ends, saving
    // nothing, when the entity names another by the time it starts or records.
    void bake(const QUuid& entityID, const QString& modelAddress, const QString& collisionModelAddress,
              bool toWorldFiles = false);
    static bool canWriteWorldFiles();
    // where the entity's recorded collision file is
    collisionrules::Where where(const QUuid& entityID) const;
    // Of these entities, those a bake would mend now: nothing recorded yet, or a file the model changed under, or one
    // made private or deleted, and nothing that refuses (refusal()). With no entities given, every Model of the world,
    // but for those driven on a custom shape (State::Custom): only a press on chosen Models replaces one. Chosen
    // Models that need no mending, all driven on already, are made again (collisionrules::pressTakes).
    QList<QUuid> wanting(const QList<QUuid>& among = QList<QUuid>()) const;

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
    // what bake() was asked
    struct Asked {
        QString modelAddress, collisionModelAddress;
        bool toWorldFiles { false };
    };
    struct Job {
        QUuid id;
        QString modelURL;       // the model the file is made from: a change under the bake drops it
        QString collisionModelURL;              // the Collision Model named when the bake began, empty for none
        ModelResource::Pointer collisionModel;  // held while it loads and is read
        int percent { 0 };
        int waits { 0 };        // how often it has waited for the model to load already
        bool toWorldFiles { false };
        hfm::collisionfile::Header header;      // of the file made, once it is (hasHeader)
        bool hasHeader { false };
        Asked asked;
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
    // true when the bake goes on waiting for a model to load; false when it has waited long enough and ended
    bool waitForModel(const QString& wordsAtTheEnd);
    // 0 when the entity's recorded file has no header read yet
    const hfm::collisionfile::Header* headerOf(const QUuid& entityID) const;
    void made(const QUuid& entityID, const Baked& baked);
    void upload(const QByteArray& bytes, const QString& fileName);
    // signed out, where the world lets the builder write its files: the world's own asset server
    void uploadToWorld(const QByteArray& bytes, const QString& fileName);
    // fetches the saved file as the world's server will, signed out, and records it only if that reads the same file
    void checkReach(const QString& url);
    // saved: where the file went, for the builder ("Saved to My Files.")
    void record(const QString& url, const QString& saved);
    void finish(bool ok, const QString& words);
    bool isQueued(const QUuid& entityID) const;
    void askHeader(const QString& url);
    // a file in the world's own files: asked of the world's asset server
    void askWorldHeader(const QString& url);
    void askNextWorldHeader();
    void worldHeaderAnswered(const QString& url, int world, bool gone, const QByteArray& bytes);
    void forgetWorldFiles();
    void headerGone(const QString& url);
    void headerRead(const QString& url, const QByteArray& bytes);

    std::unique_ptr<Job> _job;
    std::vector<QUuid> _pending;
    QHash<QUuid, Asked> _asked;     // of the bake under way and those waiting

    // what a recorded file was made from, by its address
    QHash<QString, hfm::collisionfile::Header> _headers;
    QSet<QString> _headersAsked;
    // files in the world's own files, with when their header was last asked for (msecs since the epoch)
    QHash<QString, qint64> _worldAsked;
    QStringList _worldWaiting;      // asked for, waiting their turn
    int _worldAsking { 0 };         // out at the world's asset server now
    int _world { 0 };               // counts the worlds visited: an answer belongs to the world it was asked of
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
    // An entity's Collision Model as last read from its user data, with that text: the text is parsed again only when
    // it is another (the Inspector asks once a second for every Model selected).
    struct NamedCollisionModel {
        QString userData;
        QString address;
    };
    mutable QHash<QUuid, NamedCollisionModel> _named;
    QString collisionModelIn(const QUuid& entityID, const QString& userData) const;
};

#endif // hifi_CollisionBaker_h
