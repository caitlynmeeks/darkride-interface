//
//  PageLinksTests.cpp
//  tests/page-links/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PageLinksTests.h"

#include <QtTest/QtTest>

#include "ui/PageLinks.h"

QTEST_MAIN(PageLinksTests)

namespace {

// every in-app web view adds this to the address it hands over (FlickableWebViewCore's urlTag)
QString tagged(const QString& address) {
    return address + (address.contains(QChar('?')) ? QStringLiteral("&") : QStringLiteral("?")) +
           QStringLiteral("noDownload=false");
}

void expect(const QStringList& addresses, bool taken) {
    for (const QString& address : addresses) {
        QVERIFY2(pagelinks::appTakes(address) == taken, qPrintable(address));
        QVERIFY2(pagelinks::appTakes(tagged(address)) == taken, qPrintable(tagged(address)));
    }
}

}

// a world's address, in each scheme the app knows, goes to the address manager as before
void PageLinksTests::testWorldAddresses() {
    expect({ "hifi://port-amarelle", "hifi://port-amarelle/10,2,3", "tivoli://cinema", "darkride://cinema/0,0,0",
             "hifi://127.0.0.1:40102", "hifi:cinema" }, true);
}

// a script, an avatar and an avatar attachment: the app asks the visitor before anything happens
void PageLinksTests::testFilesThatAsk() {
    expect({ "https://example.com/tools/fly.js", "https://example.com/FLY.JS", "https://example.com/me.fst",
             "https://example.com/hat.ava.json", "file:///Users/someone/fly.js" }, true);
}

// entities (Build mode and an import as the visitor, no question): never from a page, whatever the form
void PageLinksTests::testEntityFilesRefused() {
    expect({ "https://example.com/room.json", "https://example.com/ROOM.JSON", "https://example.com/room.json#top",
             "https://example.com/room.svo", "https://example.com/room.svo.json", "file:///Users/someone/room.json",
             "https://example.com/room.js.json", "https://example.com/scripts.js/room.json" }, false);
}

// the other imports that run without a question (a zip, a picture), ordinary pages, and other kinds of address
void PageLinksTests::testOtherImportsRefused() {
    expect({ "https://example.com/pack.zip", "https://example.com/photo.jpg", "https://example.com/photo.PNG",
             "https://example.com/", "https://example.com/index.html", "about:blank", "data:application/json,{}",
             "atp:/cube.fbx", "" }, false);
}

// endings that only look like a kind, and addresses that don't parse
void PageLinksTests::testOddForms() {
    expect({ "https://example.com/pack.zip/", "https://example.com/fly.js/", "https://example.com/jsonjs",
             "http://[" }, false);
    expect({ "https://example.com/room.json.js" }, true);   // a script by its ending: the app asks first
}
