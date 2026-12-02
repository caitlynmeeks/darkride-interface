//
//  PageLinksTests.h
//  tests/page-links/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PageLinksTests_h
#define hifi_PageLinksTests_h

#include <QtCore/QObject>

class PageLinksTests : public QObject {
    Q_OBJECT
private slots:
    void testWorldAddresses();
    void testFilesThatAsk();
    void testEntityFilesRefused();
    void testOtherImportsRefused();
    void testOddForms();
};

#endif // hifi_PageLinksTests_h
