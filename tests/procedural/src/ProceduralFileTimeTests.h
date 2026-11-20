//
//  ProceduralFileTimeTests.h
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ProceduralFileTimeTests_h
#define hifi_ProceduralFileTimeTests_h

#include <string>

#include <QtCore/QString>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

// A Procedural whose shader is a local file reads the file again when the file's modified time is newer than the
// time of its last read (a builder edits the file and sees the change). These check that the time of the last read
// belongs to the file it was read from: a material given ANOTHER file reads that file whatever its time is (older
// than, or the same as, the file before it), and a file edited in place is still read again.
class ProceduralFileTimeTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void anOlderFragmentFileIsRead();
    void aFragmentFileWithTheSameTimeIsRead();
    void theFirstFragmentFileGivenAgainIsRead();
    void aVertexFileThatIsNotNewerIsRead();
    void aFileEditedInPlaceIsReadAgain();
    void anUnchangedFileIsNotBuiltAgain();

private:
    QString fileWith(const QString& name, const std::string& text, qint64 modifiedMs);

    QTemporaryDir _folder;
};

#endif // hifi_ProceduralFileTimeTests_h
