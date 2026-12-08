//
//  UpdaterFetchTests.h
//  tests/updater-fetch/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdaterFetchTests_h
#define hifi_UpdaterFetchTests_h

#include <QtCore/QObject>

class UpdaterFetchTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // rules with no network
    void testUrlRules();
    void testPlainFileNames();
    void testNetworkErrorKinds();
    void testFileMatches();

    // checks (the feed)
    void testGoodFeedAndTheRequestBytes();   // the control; docs' Q10: the exact request is printed
    void testFeedVerdictPassesThrough();
    void testFeedOverCapByLength();
    void testFeedOverCapCounted();
    void testRedirectIsRefused();
    void testStatusesAreServerFailures();   // 404, 500, 401, 407: nothing answered
    void testContentEncodingIsRefused();
    void testUntrustedCertificateFails();
    void testWrongHostCertificateFails();

    // downloads
    void testAutomaticDownloadIsCappedAndVerified();   // the server closes right after the last byte
    void testAutomaticDownloadServerKeepsOpen();       // the server waits for the client to close first
    void testAutomaticDownloadServerHalfCloses();      // close_notify + FIN, then the server waits
    void testByHandDownloadIsNotCapped();
    void testNotEnoughFreeSpace();
    void testLeftoversAreReplaced();
    void testLengthOverSignedSizeIsRefused();
    void testLengthUnderSignedSizeIsRefused();
    void testBytePastSignedSizeIsRefused();
    void testShortFileIsRefused();
    void testWrongHashIsRefused();
    void testDroppedDownloadFails();             // its server ignores Range: the resume gets a 200 = failure

    // resumes after a close (what the reply held is taken first, then a Range request for the rest)
    void testResumeAfterCloseCapped();           // a close at 3.5 MiB, then a good 206: verified
    void testResumeAfterCloseByHand();
    void testResumeRefusedWith200EndsSafely();
    void testResumeLiesAreRefused();             // wrong start / total / length, gzip, multipart, redirect
    void testResumeChangedFileFails();           // another ETag on the 206 (a host that ignores If-Range)
    void testFourthCloseFails();
    void testCheckNeverResumes();                // security (h): a feed closed mid-body = a plain failure
    void testDeletedJobLeavesNoFile();
    void testNoProgressTimesOut();               // 30 s by design
    void testAutomaticPauseResumesWithoutBurst(); // performance M1: 5 s paused
    void testByHandPauseHoldsSixtySeconds();      // physics N-b, security M3 + S1, performance M3: 60 s paused
};

#endif // hifi_UpdaterFetchTests_h
