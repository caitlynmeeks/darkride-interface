//
//  ServerTrace.h
//  libraries/networking/src
//
//  A trace of a world server, asked for on its command line only: the domain server and each assignment client start
//  the shared tracer at their start and write one Chrome-trace file (it opens in Perfetto) after a number of seconds,
//  or at a clean stop if that comes first. Never a setting, a packet or the settings page: it makes a server write a
//  file. Without the two options nothing runs: no tracer started, no timer, no file. Not on a production world
//  without pm's word: the write stalls the server once, a hitch for everyone connected.
//
//  Created by servers on 2026-11-23.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ServerTrace_h
#define hifi_ServerTrace_h

#include <QtCore/QCommandLineOption>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

class QCommandLineParser;

namespace server_trace {

// events wait in memory until the write, so the time is capped
constexpr int MAX_SECONDS = 900;

// The two options, to add to a server's command-line parser: --traceFile <path> and --traceSeconds <N>
QList<QCommandLineOption> options();

// Reads the two options from a parsed command line. Both absent = no trace (true). Given wrongly = false and one line
// saying why: the program stops with it rather than run without the trace it was asked for.
bool read(const QCommandLineParser& parser, QString& whyNot);

// The checks read() makes, on the two values as given (empty = not given). They cover <path> itself, and its folder
// by really making (and removing) a small file there as the write will; the file written is made new by the write,
// private to this program's account, and never replaces anything already there.
bool check(const QString& path, const QString& seconds, QString& whyNot);

// Whether this process was asked to trace
bool asked();

// The arguments that hand a trace on to an assignment-client child (none when not asked); the monitor parent itself
// doesn't trace
QStringList childArguments();

// Starts the tracer and arms the one write; once per process (a domain server restarting itself keeps its first
// trace). Does nothing when not asked. Call it on the main thread, once the program's tracer exists.
void start(const QString& role);

// The role named in the file and its process_name: an assignment client sets it as it takes an assignment
void setRole(const QString& role);

// The role of an assignment type (Assignment::Type): entity-server, avatar-mixer, ...; anything else
// assignment-client
QString roleForAssignmentType(int type);

// The file a process writes: <path>.<role>.<pid>.json.gz
QString fileNameFor(const QString& path, const QString& role, qint64 pid);

// Writes the trace now if this process traces and hasn't written it yet (the timer, or a clean stop)
void writeNow();

// For the unit tests only (no program calls it): forget this process's options and trace, so one test process can
// try several writes
void resetForTests();

} // namespace server_trace

#endif // hifi_ServerTrace_h
