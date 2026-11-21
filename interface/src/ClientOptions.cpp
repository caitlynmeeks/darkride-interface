//
//  ClientOptions.cpp
//  interface/src
//
//  See ClientOptions.h. One QCommandLineParser, in parse() rather than process(), so that an unknown option is
//  printed and tolerated as before. Two options keep their old two-word forms (--traceFile <file> <seconds>,
//  --testScript <script> quitWhenFinished): the parser takes the first word as the value and the second lands among
//  the positional arguments, so those are read from the raw list, exactly where they stood.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ClientOptions.h"

#include <iostream>

#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QProcessEnvironment>

namespace {

ClientOptions parsedOptions;
bool parsed = false;

// a link the system hands the client (hifi:, tivoli:, darkride:); the schemes of NetworkingConstants.h, named here so
// that this file needs QtCore only
bool isLink(const QString& word) {
    for (const char* scheme : { "hifi:", "tivoli:", "darkride:" }) {
        if (word.startsWith(QLatin1String(scheme), Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

QStringList commaSeparated(const QString& value) {
    return value.split(',', Qt::SkipEmptyParts);
}

}   // namespace

const ClientOptions& ClientOptions::get() {
    Q_ASSERT_X(parsed, "ClientOptions::get", "the command line is read before main() parsed it");
    return parsedOptions;
}

int ClientOptions::optionWordCount(int argc, const char* const argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && argv[i][0] == '-' && argv[i][1] == '-' && argv[i][2] == '\0') {
            return i;
        }
    }
    return argc;
}

void ClientOptions::parse(int argc, const char* argv[]) {
    QStringList arguments;
    for (int i = 0; i < argc; ++i) {
        arguments << argv[i];
    }

    QCommandLineParser parser;
    parser.setApplicationDescription("Darkride");
    QCommandLineOption versionOption = parser.addVersionOption();
    QCommandLineOption helpOption = parser.addHelpOption();

    QCommandLineOption urlOption("url", "go to this address on start (a running client is sent there instead)", "address");
    QCommandLineOption allowMultipleInstancesOption("allowMultipleInstances", "start even when a client is running");
    QCommandLineOption cacheOption("cache", "the local data path (caches) for this run", "dir");
    QCommandLineOption scriptsOption("scripts", "the default scripts location", "path");
    QCommandLineOption tokensOption("tokens", "a launcher's access tokens: start signed in, with no sign-in screen", "json");
    QCommandLineOption displayNameOption("displayName", "the avatar's display name", "name");
    QCommandLineOption setBookmarkOption("setBookmark", "add a location bookmark before the start", "name=url");
    QCommandLineOption defaultScriptsOverrideOption("defaultScriptsOverride", "another defaultScripts.js", "path");
    QCommandLineOption clientLabelOption("clientLabel", "a label first in the window title", "text");
    QCommandLineOption traceFileOption("traceFile", "trace from the start into this file in Documents; a number of seconds may follow, to quit after", "file");
    QCommandLineOption protocolVersionOption("protocolVersion", "write the protocol signature to this file and exit", "file");
    QCommandLineOption listenPortOption("listenPort", "the node list's port", "port");
    QCommandLineOption standaloneOption("standalone", "emulate a standalone device");
    QCommandLineOption testScriptOption("testScript", "run this test script on start; the word quitWhenFinished may follow", "script");
    QCommandLineOption testResultsLocationOption("testResultsLocation", "where the test script writes its results", "dir");
    QCommandLineOption disableWatchdogOption("disableWatchdog", "no deadlock watchdog thread");
    QCommandLineOption concurrentDownloadsOption("concurrent-downloads", "the resource request limit", "n");
    QCommandLineOption avatarUrlOption("avatarURL", "the avatar for this run", "url");
    QCommandLineOption replaceAvatarUrlOption("replaceAvatarURL", "the avatar for this run, saved as the avatar", "url");
    QCommandLineOption systemCursorOption("system-cursor", "the system's cursor instead of the client's");
    QCommandLineOption displayOption("display", "preferred display plug-ins, in order", "a,b");
    QCommandLineOption disableDisplaysOption("disable-displays", "display plug-ins to leave out", "a,b");
    QCommandLineOption disableInputsOption("disable-inputs", "input plug-ins to leave out", "a,b");
    QCommandLineOption graphicsBackendOption("graphics-backend", "opengl (the default) or vulkan: for support and testing; in a build that can run Vulkan, vulkan draws the 3D view with Vulkan (panels and menus are not drawn yet) and falls back to opengl when it cannot start; other builds stay on opengl", "name");
    QCommandLineOption graphicsCardOption("graphics-card", "with --graphics-backend vulkan, for support and testing on a computer with two graphics cards: use the card whose name holds this text (for example \"RTX\" or \"Radeon\"); when no such card can be used, Darkride says so in its log and draws with opengl", "text");
    QCommandLineOption noAudioInputOption("noAudioInput", "open no microphone (no permission prompt): silence is sent");

    for (const auto& option : { urlOption, allowMultipleInstancesOption, cacheOption, scriptsOption, tokensOption,
                                displayNameOption, setBookmarkOption, defaultScriptsOverrideOption, clientLabelOption,
                                traceFileOption, protocolVersionOption, listenPortOption, standaloneOption,
                                testScriptOption, testResultsLocationOption, disableWatchdogOption,
                                concurrentDownloadsOption, avatarUrlOption, replaceAvatarUrlOption, systemCursorOption,
                                displayOption, disableDisplaysOption, disableInputsOption, graphicsBackendOption, graphicsCardOption,
                                noAudioInputOption }) {
        parser.addOption(option);
    }

    if (!parser.parse(arguments)) {
        std::cout << parser.errorText().toStdString() << std::endl;   // as before: said, and the start goes on
    }
    if (parser.isSet(versionOption)) {
        parser.showVersion();
        Q_UNREACHABLE();
    }
    if (parser.isSet(helpOption)) {
        QCoreApplication mockApp(argc, const_cast<char**>(argv));   // showHelp() wants the application's name
        parser.showHelp();
        Q_UNREACHABLE();
    }

    ClientOptions options;
    options.hasUrl = parser.isSet(urlOption);
    options.url = parser.value(urlOption);
    // The system's link handler starts the client as: Darkride -- "<link>". After "--" no word is an option, whatever
    // the link holds; only the first bare word counts, and only when it is a link.
    const QStringList bareWords = parser.positionalArguments();
    options.ignoredStartWords = bareWords.size();
    if (!options.hasUrl && !bareWords.isEmpty() && isLink(bareWords.first())) {
        options.hasUrl = true;
        options.url = bareWords.first();
        --options.ignoredStartWords;
    }
    options.allowMultipleInstances = parser.isSet(allowMultipleInstancesOption) ||
        QProcessEnvironment::systemEnvironment().contains("HIFI_ALLOW_MULTIPLE_INSTANCES");
    options.cacheDirectory = parser.value(cacheOption);
    options.scriptsPath = parser.value(scriptsOption);
    options.hasTokens = parser.isSet(tokensOption);
    options.tokens = parser.value(tokensOption);
    options.displayName = parser.value(displayNameOption);
    options.setBookmark = parser.value(setBookmarkOption);
    options.defaultScriptsOverride = parser.value(defaultScriptsOverrideOption);
    options.clientLabel = parser.value(clientLabelOption).trimmed();
    options.traceFile = parser.value(traceFileOption);
    options.protocolVersionFile = parser.value(protocolVersionOption);
    if (parser.isSet(listenPortOption)) {
        options.listenPort = parser.value(listenPortOption).toInt();   // atoi before: a bad value is 0, as it was
    }
    options.standalone = parser.isSet(standaloneOption);
    options.testScript = parser.value(testScriptOption);
    options.testResultsLocation = parser.value(testResultsLocationOption);
    options.disableWatchdog = parser.isSet(disableWatchdogOption);
    if (parser.isSet(concurrentDownloadsOption)) {
        bool ok = false;
        uint32_t limit = parser.value(concurrentDownloadsOption).toUInt(&ok);
        if (ok) {
            options.concurrentDownloads = (int)limit;
        }
    }
    options.avatarUrl = parser.value(avatarUrlOption);
    options.replaceAvatarUrl = parser.value(replaceAvatarUrlOption);
    options.systemCursor = parser.isSet(systemCursorOption);
    options.displays = commaSeparated(parser.value(displayOption));
    options.disabledDisplays = commaSeparated(parser.value(disableDisplaysOption));
    options.disabledInputs = commaSeparated(parser.value(disableInputsOption));
    options.graphicsBackend = parser.isSet(graphicsBackendOption) ? parser.value(graphicsBackendOption)
                                                                  : qEnvironmentVariable("DARKRIDE_GRAPHICS_BACKEND");
    options.graphicsCard = parser.isSet(graphicsCardOption) ? parser.value(graphicsCardOption)
                                                            : qEnvironmentVariable("DARKRIDE_GRAPHICS_CARD");
    options.noAudioInput = parser.isSet(noAudioInputOption);

    // the two-word forms: the word after the option's value, where it has always stood
    // (only among the words before a "--": after it nothing is an option, these forms included)
    const QStringList optionWords = arguments.mid(0, optionWordCount(argc, argv));
    int at = optionWords.indexOf("--traceFile");
    if (at >= 0 && at + 2 < optionWords.size()) {
        bool ok = false;
        float seconds = optionWords.at(at + 2).toFloat(&ok);
        if (ok) {
            options.traceDuration = seconds;
            --options.ignoredStartWords;   // that word was used
        }
    }
    at = optionWords.indexOf("--testScript");
    if (at >= 0 && at + 2 < optionWords.size() && optionWords.at(at + 2) == "quitWhenFinished") {
        options.testQuitWhenFinished = true;
        --options.ignoredStartWords;   // that word was used
    }

    options.ignoredStartWords = qMax(options.ignoredStartWords, 0);

    parsedOptions = options;
    parsed = true;
}
