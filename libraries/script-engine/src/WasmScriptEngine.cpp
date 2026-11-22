//
//  WasmScriptEngine.cpp
//  libraries/script-engine/src
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "WasmScriptEngine.h"

#include <algorithm>
#include <climits>
#include <chrono>

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMetaMethod>
#include <QtCore/QMetaEnum>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtCore/QUrl>

#include <AddressManager.h>
#include <AudioEffectOptions.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>
#include <NumericalConstants.h>
#include <OctreeConstants.h>
#include <PathUtils.h>
#include <PointerEvent.h>
#include <ResourceCache.h>
#include <ResourceManager.h>
#include <SanitizeText.h>
#include <ScriptCaller.h>
#include <SharedUtil.h>
#include <shared/LocalFileAccessGate.h>

#include <HostInterface.h>
#include <ObjectTable.h>
#include <SignalRelay.h>

#include "BatchLoader.h"
#include <ScriptNetworkPolicy.h>
#include "RefusedGlobal.h"
#include "ScriptApiPolicy.h"
#include "HttpRequestObject.h"
#include "ScriptCache.h"
#include "ScriptEngineLogging.h"
#include "ScriptEngines.h"
#include "WasmTypeConversions.h"
#include "WebSocketObject.h"

namespace {

const QString WASM_SUFFIX = QStringLiteral("wasm");
const QString JS_SUFFIX = QStringLiteral("js");
const int MIN_TIMEOUT_FOR_COARSE_TIMER = 200;  // below this a Qt timer is made precise, as the QtScript engine does
const int MAX_SCRIPT_QUITTING_TIME_MS = 500;
const int MAX_TERMINATED_THREAD_WAIT_MS = 2000;  // for terminated threads to be gone, before going on without them
const int MIN_TERMINATED_THREAD_WAIT_MS = 100;   // each one's own, once the scripts stopped with it used the time above
const int MAX_SCRIPT_ENDING_TIME_MS = 3000;  // for the scriptEnding handlers, before the modules are interrupted
const int MAX_STOPPED_CALL_TIME_MS = 2000;   // of that, for a call a stop found running to finish; the handlers have the rest
const int DEFAULT_SCRIPT_CALL_LIMIT_MS = 5000;  // a call into a JavaScript script, of the script's own time
const int RETIRED_MODULE_RETRY_MS = 250;  // a stopped module with a call still on the stack: looked at again then

// what the script log says when the entity modules' memory total or number is in the way: what happened, why, what
// to do (the address comes before it, from the caller)
const QString MEMORY_TOTAL_STOPPED = QStringLiteral(
    "stopped: this world's WebAssembly scripts together reached the memory a world's scripts may use, and this one "
    "holds the most. The other scripts run on. Make the script use less memory, then enter the world again");
const QString MEMORY_TOTAL_NOT_STARTED = QStringLiteral(
    "not started: this world's WebAssembly scripts together already use the memory a world's scripts may use. "
    "Make the scripts use less memory or remove one, then enter the world again");
const QString MEMORY_TOTAL_NOT_STARTED_AGAIN = QStringLiteral(
    "not started again: it was stopped earlier in this visit because this world's WebAssembly scripts reached the "
    "memory a world's scripts may use. Make the script use less memory, then enter the world again");
const QString MODULE_COUNT_NOT_STARTED = QStringLiteral(
    "not started: this world already runs as many different WebAssembly scripts as one world may. Put scripts "
    "together in one module or remove some, then enter the world again");

// A call into a JavaScript script may run this long of the script's own time (what it spends in host functions,
// a download among them, does not count): DARKRIDE_SCRIPT_CALL_LIMIT_MS, 0 for no limit; 5 s otherwise. An entity
// script is stopped past it; a client script or an agent is warned about once and goes on.
std::chrono::milliseconds scriptCallTimeLimit() {
    bool ok = false;
    const int fromEnvironment = qEnvironmentVariableIntValue("DARKRIDE_SCRIPT_CALL_LIMIT_MS", &ok);
    return std::chrono::milliseconds(ok && fromEnvironment >= 0 ? fromEnvironment : DEFAULT_SCRIPT_CALL_LIMIT_MS);
}
const int SHUTDOWN_POLL_MS = 5;
const int MAX_MODULE_ID_LENGTH = 4096;
const int MAX_DEBUG_VALUE_LENGTH = 80;

const QString ENTITY_LOAD_EXPORT = QStringLiteral("entity_load");
const QString ENTITY_UNLOAD_EXPORT = QStringLiteral("entity_unload");
const QString ENTITY_HAS_EXPORT = QStringLiteral("entity_has");
const QString ENTITY_CALL_EXPORT = QStringLiteral("entity_call");
const QString ENTITY_REMOTE_EXPORT = QStringLiteral("entity_remote");
const QString CONSOLE_EVAL_EXPORT = QStringLiteral("console_eval");

// An instance as a callback target: a callback decoded by the instance's codec calls back through it. It
// outlives the instance as a weak reference in the callbacks; a gone instance answers nothing.
class InstanceCallbackTarget : public CallbackTarget {
public:
    InstanceCallbackTarget(WasmScriptEngine* engine, const std::weak_ptr<WasmScriptEngine::ModuleInstance>& instance) :
        _engine(engine), _instance(instance) {}
    bool invoke(int32_t callback, const QVariantList& arguments, QVariant& result, QString& error) override {
        auto instance = _instance.lock();
        if (!_engine || !instance) {
            error = "the script engine is gone";
            return false;
        }
        if (QThread::currentThread() != _engine->thread()) {
            error = "a callback can only be called for its result on the script's thread";
            return false;
        }
        return _engine->invokeCallback(instance, callback, arguments, result, error);
    }
    void post(int32_t callback, const QVariantList& arguments) override {
        QPointer<WasmScriptEngine> engine = _engine;
        auto instance = _instance;
        if (engine) {
            QMetaObject::invokeMethod(engine, [engine, instance, callback, arguments] {
                auto strong = instance.lock();
                if (engine && strong) {
                    engine->postCallback(strong, callback, arguments);
                }
            }, Qt::QueuedConnection);
        }
    }
    void request(int32_t callback, const QVariantList& arguments, std::function<void(const QVariant&)> onResult) override {
        QPointer<WasmScriptEngine> engine = _engine;
        auto instance = _instance;
        if (engine) {
            QMetaObject::invokeMethod(engine, [engine, instance, callback, arguments, onResult] {
                auto strong = instance.lock();
                QVariant result;
                QString error;
                if (engine && strong) {
                    engine->invokeCallback(strong, callback, arguments, result, error);
                }
                onResult(result);
            }, Qt::QueuedConnection);
        }
    }
private:
    QPointer<WasmScriptEngine> _engine;
    std::weak_ptr<WasmScriptEngine::ModuleInstance> _instance;
};

QString suffixOf(const QString& fileNameOrUrl) {
    QUrl url(fileNameOrUrl);
    QString path = url.isValid() && !url.scheme().isEmpty() ? url.path() : fileNameOrUrl;
    return QFileInfo(path).suffix().toLower();
}

QString errorRecordMessage(const QVariant& value) {
    QVariantMap record = value.toMap().value(HostInterface::ERROR_KEY).toMap();
    QString type = record.value("type").toString();
    QString message = record.value("message").toString();
    return type.isEmpty() ? message : type + ": " + message;
}

} // namespace

// A typical module holds 1-2 MB; the figures are performance's (11-18): what a visitor's 8 GB laptop can give beside
// the app and the JavaScript guest.
const qint64 WasmScriptEngine::ENTITY_MODULE_MEMORY_LIMIT = qint64(64) * 1024 * 1024;
const qint64 WasmScriptEngine::ENTITY_MODULES_MEMORY_TOTAL = qint64(256) * 1024 * 1024;
const int WasmScriptEngine::MAX_ENTITY_MODULES = 128;

WasmScriptEngine::ModuleInstance::~ModuleInstance() {
    host.reset();
    instance.reset();
}

WasmScriptEngine::WasmScriptEngine(Context context, const QString& scriptContents, const QString& fileNameString) :
    ScriptEngine(context, scriptContents, fileNameString),
    _runsJavaScript(!isWasmScript(fileNameString)),
    _isEntitiesEngine(context == ENTITY_CLIENT_SCRIPT || context == ENTITY_SERVER_SCRIPT),
    _objects(new ObjectTable()),
    _relay(new SignalRelay(this)),
    _http(new HttpRequestFactory(this)),
    _sockets(new WebSocketFactory(this)),
    _audioEffectOptions(new AudioEffectOptionsFactory(this)),
    _resourceStates(new ResourceStates(this)) {
    WasmTypeConversions::registerAll();
    if (_isEntitiesEngine) {
        // an entities engine hosts every entity script of the world: more room
        _limits.memoryBytes = int64_t(1024) * 1024 * 1024;
    }
    if (_runsJavaScript) {
        // a call into a script may run this long of the script's own time. An entities engine hosts every entity
        // script of the world on one thread, so a runaway there holds them all: it is interrupted and that entity
        // script alone is stopped (onCallTimeLimit). A client script or an agent runs on its own, and its runaway
        // holds only itself: the call is reported in the log once and goes on, as on QtScript (Caity's choice,
        // 2026-10-24). stop() interrupts a call as before, up to the script's scriptEnding handlers; interruptRunningCall
        // interrupts those too.
        if (_isEntitiesEngine) {
            _limits.callTimeout = scriptCallTimeLimit();
        } else {
            _limits.callTimeout = std::chrono::milliseconds(0);
            _limits.callWarning = scriptCallTimeLimit();
        }
    }
}

WasmScriptEngine::~WasmScriptEngine() {
    stopTimers();
    std::lock_guard<std::mutex> lock(_instancesMutex);
    _starting.clear();
    _entityModules.clear();
    _retiredModules.clear();
    _main.reset();
}

bool WasmScriptEngine::isWasmScript(const QString& fileNameOrUrl) {
    return suffixOf(fileNameOrUrl) == WASM_SUFFIX;
}

bool WasmScriptEngine::isJavaScriptFile(const QString& fileNameOrUrl) {
    return suffixOf(fileNameOrUrl) == JS_SUFFIX;
}

std::shared_ptr<WasmRuntime> WasmScriptEngine::runtime() {
    static std::shared_ptr<WasmRuntime> shared = std::make_shared<WasmRuntime>();
    return shared;
}

QString WasmScriptEngine::javascriptGuestPath() {
    QString fromEnvironment = qEnvironmentVariable("DARKRIDE_JS_WASM");
    if (!fromEnvironment.isEmpty()) {
        return fromEnvironment;
    }
    const QString applicationDir = QCoreApplication::applicationDirPath();
    const QStringList candidates {
        applicationDir + "/../Resources/wasm/darkride-js.wasm",  // an application bundle
        applicationDir + "/resources/wasm/darkride-js.wasm"      // a plain executable (the servers, Linux, Windows)
    };
    for (const QString& candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return QFileInfo(candidate).absoluteFilePath();
        }
    }
    return candidates.last();
}

bool WasmScriptEngine::hasJavaScriptGuest() {
    const QString path = javascriptGuestPath();
    if (QFileInfo::exists(path)) {
        return true;
    }
    static std::once_flag warned;
    std::call_once(warned, [&path] {
        qCWarning(scriptengine) << "No JavaScript guest module at" << path << "- JavaScript scripts can't run";
    });
    return false;
}

// The guest is one module for every JavaScript script of the process: compiled once, shared.
std::shared_ptr<WasmModule> WasmScriptEngine::javascriptGuestModule(QString& error) {
    static std::mutex mutex;
    static std::shared_ptr<WasmModule> cached;
    static QString cachedPath;
    std::lock_guard<std::mutex> lock(mutex);
    const QString path = javascriptGuestPath();
    if (cached && cachedPath == path) {
        return cached;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = "the JavaScript guest module is not at " + path;
        return nullptr;
    }
    auto started = usecTimestampNow();
    // The guest stops by itself when the host says so (QuickJS's interrupt handler asks through the "interrupted"
    // import), so it runs without the runtime's deadline checks in its loops; a guest built before it asked keeps
    // the checks, or nothing could stop it.
    const QByteArray bytes = file.readAll();
    std::shared_ptr<WasmModule> module = runtime()->compile(bytes, error, WasmRuntime::Interruption::Cooperative);
    if (module && !module->imports().contains("darkride.interrupted")) {
        qCWarning(scriptengine) << "The JavaScript guest" << path << "does not ask whether to stop; it runs with the runtime's checks";
        module = runtime()->compile(bytes, error);
    }
    if (module) {
        qCDebug(scriptengine) << "JavaScript guest" << path << "compiled in" << (usecTimestampNow() - started) / 1000 << "ms";
        cached = module;
        cachedPath = path;
    }
    return module;
}

bool WasmScriptEngine::hasValidScriptSuffix(const QString& scriptFileName) {
    return isWasmScript(scriptFileName) || ScriptEngine::hasValidScriptSuffix(scriptFileName);
}

// --- registrations ---------------------------------------------------------------------------------------------

void WasmScriptEngine::registerGlobalObject(const QString& name, QObject* object) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, name, object] { registerGlobalObject(name, object); });
        return;
    }
    if (!object) {
        qCDebug(scriptengine) << "WasmScriptEngine: global" << name << "is null, not registered";
        return;
    }
    if (holdsWorldRules() && !ScriptApiPolicy::allowsGlobal(name)) {
        // a world's scripts don't get this one: a stand-in of the same name, with no members
        object = new RefusedGlobal(name, this);
    }
    if (_objects->global(name) == ObjectTable::NULL_HANDLE) {
        _objects->registerGlobal(name, object);
    }
}

void WasmScriptEngine::registerAppObject(const QString& name, QObject* object) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, name, object] { registerAppObject(name, object); });
        return;
    }
    // before the engine starts (security's conditions for Make): the member gate (makeInstance) reads the classes
    // once, as the instance is made, and nothing joins a running script
    static const QRegularExpression NAME("^[A-Z][A-Za-z]{2,40}$");
    if (!object || _isInitialized || isRunning() || !NAME.match(name).hasMatch()) {
        qCWarning(scriptengine) << "WasmScriptEngine: the app object" << name
                                << "is refused: none, a name that isn't plain, or the engine has started";
        return;
    }
    _appClasses.insert(object->metaObject());
    _appObjects.append({ name, object });
}

// The app's objects go in last, after the engine's and the app's own globals: a name already given, one the script
// API uses (ScriptApiPolicy's globals) or one of JavaScript's own is refused, so an app object never stands in for a
// global the policy rules.
void WasmScriptEngine::installAppObjects() {
    static const QStringList JAVASCRIPT { "Object", "Function", "Array", "String", "Number", "Boolean", "Symbol", "BigInt",
                                          "Math", "JSON", "Date", "RegExp", "Promise", "Reflect", "Proxy", "Map", "Set",
                                          "WeakMap", "WeakSet", "WeakRef", "ArrayBuffer", "DataView", "Intl", "Atomics",
                                          "Iterator", "FinalizationRegistry", "XMLHttpRequest", "WebSocket", "Script",
                                          "Entities", "MyAvatar", "Settings", "Messages", "Assets", "Account" };
    for (const auto& entry : _appObjects) {
        const QString& name = entry.first;
        if (!entry.second || _objects->global(name) != ObjectTable::NULL_HANDLE || ScriptApiPolicy::allowsGlobal(name) ||
            JAVASCRIPT.contains(name) || name.endsWith("Array") || name.endsWith("Error")) {
            qCWarning(scriptengine) << "WasmScriptEngine: the app object" << name << "is refused: the name is taken";
            _appClasses.remove(entry.second ? entry.second->metaObject() : nullptr);
            continue;
        }
        _objects->registerGlobal(name, entry.second);
    }
    _appObjects.clear();
}

namespace {

// an app object's class's own members (registerAppObject): from its offsets on, none of QObject's (deleteLater,
// destroyed, objectName), and no method that returns a pointer
bool isOwnMethod(const QMetaObject* meta, const QByteArray& name, QMetaMethod::MethodType wanted) {
    for (int i = meta->methodOffset(); i < meta->methodCount(); ++i) {
        const QMetaMethod method = meta->method(i);
        if (method.name() != name) {
            continue;
        }
        const bool callable = wanted == QMetaMethod::Signal ? method.methodType() == QMetaMethod::Signal
                                                            : method.methodType() == QMetaMethod::Method ||
                                                                  method.methodType() == QMetaMethod::Slot;
        if (callable && !QByteArray(method.typeName()).endsWith('*')) {
            return true;
        }
    }
    return false;
}

bool isOwnProperty(const QMetaObject* meta, const QByteArray& name) {
    const int index = meta->indexOfProperty(name.constData());
    return index >= meta->propertyOffset() && !QByteArray(meta->property(index).typeName()).endsWith('*');
}

}  // namespace

void WasmScriptEngine::registerGlobalValue(const QString& name, const QVariant& value) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, name, value] { registerGlobalValue(name, value); });
        return;
    }
    if (!_globalValues.contains(name)) {
        _globalValues.insert(name, value);
    }
}

// --- loading ----------------------------------------------------------------------------------------------------

void WasmScriptEngine::loadURL(const QUrl& scriptURL, bool reload) {
    if (_isRunning) {
        return;
    }
    if (_runsJavaScript) {
        // the text, as the QtScript engine fetches it
        ScriptEngine::loadURL(scriptURL, reload);
        return;
    }
    QUrl url = expandScriptUrl(scriptURL);
    _fileNameString = url.toString();
    _isReloading = reload;
    if (!hasValidScriptSuffix(_fileNameString)) {
        scriptErrorMessage("File extension of file: " + addressForLog(_fileNameString) +
                           " is not a currently supported script type");
        _loadFailureReason = "not-a-script";
        emit errorLoadingScript(_fileNameString);
        return;
    }
    const int maxRetries = 0;
    auto scriptCache = DependencyManager::get<ScriptCache>();
    scriptCache->getScriptBytes(url.toString(), [this](const QString& url, const QByteArray& bytes, bool success, const QString& status) {
        qCDebug(scriptengine) << "loadURL (module)" << addressForLog(url) << status << QThread::currentThread();
        if (!success || bytes.isEmpty()) {
            scriptErrorMessage("ERROR Loading module (" + status + "):" + addressForLog(url));
            _loadFailureReason = loadFailureReason(QUrl(url), success ? QString() : status);
            emit errorLoadingScript(_fileNameString);
            return;
        }
        _moduleBytes = bytes;
        emit scriptLoaded(url);
    }, reload, maxRetries);
}

// An agent is handed its script as text by the assignment client; a module needs its bytes, fetched here from
// the script's URL, waited for on this thread.
bool WasmScriptEngine::fetchModuleBytes() {
    QUrl url(_fileNameString);
    if (!url.isValid() || url.scheme().isEmpty()) {
        return false;
    }
    // the cache's answer can come after a stop ended the wait, so it lands in a shared record, never in this frame
    struct Pending {
        bool done { false };
        bool ok { false };
        QString failure;
        QByteArray bytes;
    };
    auto pending = std::make_shared<Pending>();
    auto scriptCache = DependencyManager::get<ScriptCache>();
    scriptCache->getScriptBytes(url.toString(), [pending](const QString&, const QByteArray& bytes, bool success, const QString& status) {
        pending->ok = success && !bytes.isEmpty();
        pending->failure = status;
        pending->bytes = bytes;
        pending->done = true;
    }, false, 0);
    while (!pending->done && !isStopping()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    if (!pending->done) {
        return false;  // stopping: the answer, if it comes, goes nowhere
    }
    if (!pending->ok) {
        scriptErrorMessage("ERROR Loading module (" + pending->failure + "):" + _fileNameString);
        return false;
    }
    _moduleBytes = pending->bytes;
    return true;
}

// --- running ----------------------------------------------------------------------------------------------------

bool WasmScriptEngine::worldWasLeft() const {
    return holdsWorldRules() && ScriptCaller::isRetired(_worldId);
}

void WasmScriptEngine::run() {
    if (QThread::currentThread() != qApp->thread() && _context == Context::CLIENT_SCRIPT && !holdsWorldRules()) {
        hifi::scripting::setLocalAccessSafeThread(true);
    }
    if (QThread::currentThread() != qApp->thread() && holdsWorldRules()) {
        // this thread runs only a world's scripts (the world's entity scripts, or an avatar's as a world of their
        // own): whatever is called on it is a world's script's, also a call no guard marks (ScriptCaller). Nothing
        // clears the mark: the thread is this engine's own (runInThread makes a new one for each engine, never from a
        // pool) and ends with it.
        ScriptCaller::markThreadAsWorld(_worldId);
    }
    QSharedPointer<ScriptEngines> scriptEngines(_scriptEngines);
    if (!scriptEngines || scriptEngines->isStopped()) {
        return;
    }
    scriptInfoMessage((_runsJavaScript ? "JavaScript on the WebAssembly script engine starting:" : "WebAssembly script engine starting:") + getFilename());

    if (!_isInitialized) {
        _isInitialized = true;
        DependencyManager::get<EntityScriptingInterface>()->init();
        registerStandardGlobals();
    }
    registerEngineGlobals();
    installAppObjects();

    _isRunning = true;
    emit runningStateChanged();

    // a world's script whose world was left before it could start (a world change at that very moment) would get
    // nothing done: its start would only meet refusals (qa 11-14: the guest's start then read an answer that never
    // came). It doesn't start, and ends as any script does.
    const bool worldLeft = worldWasLeft();
    if (worldLeft) {
        qCDebug(scriptengine) << "not started, its world was left:" << getFilename();
    }
    if (!worldLeft && startMain()) {
        loop();
    }
    stopAll();
    // the objects made for the script alone go with it, on this thread
    _objects->releaseOwned();

    emit finished(_fileNameString, qSharedPointerCast<ScriptEngine>(sharedFromThis()));
    hifi::scripting::setLocalAccessSafeThread(false);
    _isRunning = false;
    emit runningStateChanged();
    emit doneRunning();
}

void WasmScriptEngine::registerEngineGlobals() {
    // the network objects XMLHttpRequest and WebSocket are built on in the guest; and WebSocketServers, which makes
    // listening sockets, for an agent alone (the operator's own script): a world's entity scripts, on a client or on
    // the entity script server, get none (security's ruling, 2026-11-04)
    registerGlobalObject("Http", _http);
    registerGlobalObject("Sockets", _sockets);
    if (_context == Context::AGENT_SCRIPT) {
        registerGlobalObject("WebSocketServers", new WebSocketServerFactory(this));
    }
    // two globals a script had as a native constructor and a plain object
    registerGlobalObject("AudioEffectOptions", _audioEffectOptions);
    registerGlobalObject("Resource", _resourceStates);
    // a constant a script gets as a number
    registerGlobalValue("TREE_SCALE", QVariant(TREE_SCALE));
}

QStringList WasmScriptEngine::registeredGlobalNames() const {
    return _objects->globalNames();
}

QString WasmScriptEngine::registeredGlobalClass(const QString& name) const {
    const QObject* object = _objects->object(_objects->global(name));
    return object ? QString(object->metaObject()->className()) : QString();
}

// An instance of a module in this engine: its codec (with this engine's table, the serializer and the
// instance as the callback target), its host interface (logging into this script's log, failures stopping
// what they must), instantiated with WASI, its C runtime initialised, its script_start called.
WasmScriptEngine::ModuleInstancePointer WasmScriptEngine::makeInstance(const QString& name, const std::shared_ptr<WasmModule>& module,
                                                                       const WasmInstance::Limits& limits, QString& error,
                                                                       bool entityModule) {
    auto instance = std::make_shared<ModuleInstance>();
    instance->name = name;
    instance->entityModule = entityModule;
    instance->module = module;
    instance->codec = std::make_unique<ValueCodec>(_objects.get());
    instance->target = std::make_shared<InstanceCallbackTarget>(this, instance);
    instance->codec->setCallbackTarget(instance->target);
    WasmInstance::Limits instanceLimits = limits;
    if (_runsJavaScript && !entityModule && module->interruption() == WasmRuntime::Interruption::Epoch) {
        // an older guest, which does not ask whether to stop: its only interruption would be a trap, which breaks
        // the guest and every script in it, so it keeps no time limit, as before (stop() still interrupts it).
        // An entity script's own module is not the guest: it keeps the limit it was given, and a call past it is
        // ended by a trap that stops that module alone
        instanceLimits.callTimeout = std::chrono::milliseconds(0);
    }
    instance->instance = std::make_unique<WasmInstance>(module, instanceLimits);
    if (entityModule) {
        // the handler lives in the instance, which lives in *instance: the plain pointer is good for its length
        ModuleInstance* self = instance.get();
        instance->instance->setCheckpointHandler([this, self] { noteModuleMemory(self); });
    }
    // a stop reaches the instance while it starts too (its initializer, the script's top level), not only once it is
    // the main or an entity module: it is listed as starting, and a stop that came before is applied to it, in one
    // locked step. Started, the caller hands it over (handOver); failed, it goes from the list here
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        _starting.push_back(instance);
        if (_isStopping) {
            stopInstances();
        }
    }
    struct StartingFailed {
        WasmScriptEngine* engine;
        ModuleInstancePointer instance;
        bool started { false };
        ~StartingFailed() {
            if (!started) {
                std::lock_guard<std::mutex> lock(engine->_instancesMutex);
                if (!instance->retired && instance->instance && instance->instance->isStopRequested()) {
                    engine->_startEndedByStop = true;  // for stopAll's line: it is on no list by then
                }
                if (!instance->retired && instance->instance && instance->instance->isStopAsked()) {
                    engine->_startStopAsked = true;
                }
                engine->handOver(instance);
            }
        }
    } startingFailed { this, instance };
    if (instanceLimits.callWarning.count() > 0) {
        // logged at once, from inside the long call: a message queued to this thread would wait for the call to end
        const QString scriptName = name;
        instance->instance->setCallWarningHandler([this, scriptName](std::chrono::milliseconds elapsed) {
            scriptWarningMessage(QString("%1: a call into the script has run %2 ms of its own time and goes on; "
                                         "it may be stuck (a client script or an agent is not stopped)")
                                     .arg(scriptName).arg(elapsed.count()));
        });
    }
    instance->host = std::make_unique<HostInterface>(*instance->instance, *_objects, *instance->codec, *_relay);
    if (holdsWorldRules()) {
        // a world's scripts: the script API policy, held by the host at describe, call, read and write
        HostInterface::MemberGate gate;
        gate.allowsClass = &ScriptApiPolicy::allowsClass;
        gate.deniesMethod = &ScriptApiPolicy::deniesMethod;
        gate.deniesPropertyWrite = &ScriptApiPolicy::deniesPropertyWrite;
        gate.deniesPropertyRead = &ScriptApiPolicy::deniesPropertyRead;
        gate.deniesSignal = &ScriptApiPolicy::deniesSignal;
        gate.checksDelivery = &ScriptApiPolicy::checksDelivery;
        gate.holdsBackDelivery = &ScriptApiPolicy::holdsBackDelivery;
        gate.deliversBare = &ScriptApiPolicy::deliversBare;
        if (_context == Context::ENTITY_CLIENT_SCRIPT) {
            // a world's entity scripts read their own world's address (an avatar's scripts and Make's, worlds of
            // their own that travel with the visitor, read the live one)
            ScriptApiPolicy::noteEntitiesWorld(_worldId);
            gate.readsInstead = &ScriptApiPolicy::readsWorldAddress;
        }
        gate.refusalLine = &ScriptApiPolicy::refusalLine;
        gate.allowsAfterWorldLeft = &ScriptApiPolicy::allowsAfterWorldLeft;
        gate.keepsDeliveryAfterWorldLeft = &ScriptApiPolicy::keepsDeliveryAfterWorldLeft;
        if (!_appClasses.isEmpty()) {
            // the app's own objects for this engine (registerAppObject): exactly their classes, all members
            const QSet<const QMetaObject*> own = _appClasses;
            gate.allowsClass = [own](const QMetaObject* meta) {
                return own.contains(meta) || ScriptApiPolicy::allowsClass(meta);
            };
            gate.deniesMethod = [own](const QMetaObject* meta, const QByteArray& name) {
                return own.contains(meta) ? !isOwnMethod(meta, name, QMetaMethod::Method)
                                          : ScriptApiPolicy::deniesMethod(meta, name);
            };
            gate.deniesPropertyWrite = [own](const QMetaObject* meta, const QByteArray& name) {
                return own.contains(meta) ? !isOwnProperty(meta, name) : ScriptApiPolicy::deniesPropertyWrite(meta, name);
            };
            gate.deniesPropertyRead = [own](const QMetaObject* meta, const QByteArray& name) {
                return own.contains(meta) ? !isOwnProperty(meta, name) : ScriptApiPolicy::deniesPropertyRead(meta, name);
            };
            gate.deniesSignal = [own](const QMetaObject* meta, const QByteArray& name) {
                return own.contains(meta) ? !isOwnMethod(meta, name, QMetaMethod::Signal)
                                          : ScriptApiPolicy::deniesSignal(meta, name);
            };
            gate.checksDelivery = [own](const QMetaObject* meta, const QByteArray& name) {
                return !own.contains(meta) && ScriptApiPolicy::checksDelivery(meta, name);
            };
        }
        if (getType() == Type::AVATAR) {
            // the scripts of the avatar the visitor wears (ScriptEngines::loadAvatarScript sets the type before the
            // script is fetched, so before this gate is made): that avatar's own settings too
            auto denies = gate.deniesMethod;
            gate.deniesMethod = [denies](const QMetaObject* meta, const QByteArray& name) {
                return denies(meta, name) && !ScriptApiPolicy::allowsForWornAvatarScripts(meta, name);
            };
        }
        instance->host->setMemberGate(std::move(gate));
    }
    // the calls the app records with their caller's world (the avatar's animation overrides, undone for a world it leaves)
    HostInterface::CallNote note;
    note.notesClass = &ScriptApiPolicy::notesClass;
    note.note = &ScriptApiPolicy::noteCall;
    instance->host->setCallNote(std::move(note));
    instance->host->setLogger([this](int level, const QString& text) {
        switch (level) {
            case HostInterface::Print:
                scriptPrintedMessage(text);
                break;
            case HostInterface::Info:
                scriptInfoMessage(text);
                break;
            case HostInterface::Warning:
                scriptWarningMessage(text);
                break;
            case HostInterface::Error:
                scriptErrorMessage(text);
                break;
            default:
                qCDebug(scriptengine).noquote() << "[" + getFilename() + "]" << text;
                break;
        }
    });
    std::weak_ptr<ModuleInstance> weak = instance;
    instance->host->setFailureHandler([this, weak](const QString& entry, const QString& failure) {
        onModuleFailure(weak.lock(), entry, failure);
    });
    instance->host->setTimeLimitHandler([this, weak](const QString& entry, const QString& entity, const QString& reason) {
        onCallTimeLimit(weak.lock(), entry, entity, reason);
    });
    instance->host->install();
    instance->instance->enableWasi();
    if (!instance->instance->instantiate(error)) {
        error = "cannot instantiate " + name + ": " + error;
        return nullptr;
    }
    // an entity module that takes the engine's modules past their memory total does not start: with what it holds
    // as it is made, after its initializer, or after its start
    auto overMemoryTotal = [&] {
        if (entityModule) {
            noteModuleMemory(instance.get());
        }
        if (!instance->overMemoryTotal) {
            return false;
        }
        error = name + " is " + MEMORY_TOTAL_NOT_STARTED;
        _stoppedForMemory.insert(name);     // not compiled and started again each time its entity changes
        return true;
    };
    if (overMemoryTotal()) {
        return nullptr;
    }
    for (const char* required : { "alloc", "script_start" }) {
        if (!instance->instance->hasExport(required)) {
            error = QString("%1 does not export %2, which a script module must").arg(name, required);
            return nullptr;
        }
    }
    if (instance->instance->hasExport("_initialize")) {
        // a reactor's initializer (its C runtime's constructors), before anything else is called
        std::vector<WasmValue> results;
        ++_callDepth;
        bool initialized = instance->instance->call("_initialize", {}, results, error);
        --_callDepth;
        if (!initialized) {
            error = name + " failed to initialize: " + error;
            return nullptr;
        }
        if (overMemoryTotal()) {
            return nullptr;
        }
    }
    // the world may have been left while the module was compiled and made (qa 11-15: 8 of 10 starts at a world change,
    // after run()'s own check): its start would meet only refusals (the guest's start asks for its source first), so
    // it doesn't start
    beforeScriptStart();
    if (worldWasLeft()) {
        error = "its world was left before it started";
        return nullptr;
    }
    beforeGuestStart();
    instance->running = true;
    ++_callDepth;
    bool started = instance->host->callScriptStart(error);
    --_callDepth;
    if (overMemoryTotal() || !started) {
        instance->running = false;
        return nullptr;
    }
    startingFailed.started = true;
    return instance;
}

// The instance makeInstance listed as starting is off that list: it is the main or an entity module now, in the same
// locked step, or it failed. The caller holds _instancesMutex.
void WasmScriptEngine::handOver(const ModuleInstancePointer& instance) {
    _starting.erase(std::remove(_starting.begin(), _starting.end(), instance), _starting.end());
}

static bool wasmEntityScriptsEnabled();

bool WasmScriptEngine::startMain() {
    QString error;
    std::shared_ptr<WasmModule> module;
    if (_runsJavaScript) {
        // the entities engine and the console's start with no script of their own
        if (_scriptContents.isEmpty() && !_isEntitiesEngine && _fileNameString != CONSOLE_SCRIPT_NAME) {
            scriptErrorMessage("No script to run: " + _fileNameString);
            return false;
        }
        module = javascriptGuestModule(error);
        if (!module) {
            scriptErrorMessage("Cannot run " + getFilename() + " on WebAssembly: " + error);
            return false;
        }
    } else {
        if (holdsWorldRules() && !wasmEntityScriptsEnabled()) {
            // a module under a world's rules (a worn avatar's script) runs only where a world's entity modules do
            scriptWarningMessage("A WebAssembly script of a world or a worn avatar is not run: " + getFilename() +
                                 " (DARKRIDE_WASM_ENTITY_SCRIPTS=1 enables it, for development)");
            return false;
        }
        if (_moduleBytes.isEmpty() && !fetchModuleBytes()) {
            scriptErrorMessage("No module to run: " + _fileNameString);
            return false;
        }
        module = runtime()->compile(_moduleBytes, error);
        if (!module) {
            scriptErrorMessage("Cannot compile " + getFilename() + ": " + error);
            return false;
        }
    }
    ModuleInstancePointer main = makeInstance(getFilename(), module, _limits, error);
    if (!main) {
        if (worldWasLeft()) {
            qCDebug(scriptengine) << "not started, its world was left:" << getFilename();
        } else if (!_startStopAsked) {
            scriptErrorMessage(error);  // a stop while it started is what was asked for, not a failure
        }
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        _main = main;
        handOver(main);
    }
    return !_isFinished;
}

void WasmScriptEngine::loop() {
    using clock = std::chrono::steady_clock;
    const std::chrono::microseconds FRAME(USECS_PER_SECOND / SCRIPT_FPS + 1);
    QSharedPointer<ScriptEngines> scriptEngines(_scriptEngines);
    auto entityScriptingInterface = DependencyManager::get<EntityScriptingInterface>();
    clock::time_point startTime = clock::now();
    int thisFrame = 0;
    _lastUpdate = usecTimestampNow();

    while (!_isFinished) {
        // a steady SCRIPT_FPS: the next frame is on the schedule from the start, and a script that fell more
        // than a frame behind starts a new schedule rather than catching up in a burst
        clock::time_point target = startTime + (++thisFrame * FRAME);
        clock::time_point now = clock::now();
        if (now > target + FRAME) {
            startTime = now;
            thisFrame = 0;
            target = now;
        }
        auto sleepFor = std::chrono::duration_cast<std::chrono::milliseconds>(target - now);
        if (!scriptEngines->getBypassScriptThrottling() && sleepFor > std::chrono::milliseconds(0)) {
            // the sleep is an event loop: queued signals, timers and invocations from other threads run here
            QEventLoop eventLoop;
            QTimer timer;
            timer.setSingleShot(true);
            timer.setTimerType(Qt::PreciseTimer);
            connect(&timer, &QTimer::timeout, &eventLoop, &QEventLoop::quit);
            timer.start(int(sleepFor.count()));
            eventLoop.exec();
        } else {
            QCoreApplication::processEvents();
        }
        // What was deleted later inside that loop goes now. Qt runs a deferred delete only once a loop lower than the
        // one it was asked for in has control, and this thread runs no other loop: a request's network reply, and an
        // object the script let go of while a reply was being delivered, would otherwise stay for good (an agent
        // posting what it hears grew without end, 2026-10-25).
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (_isFinished) {
            break;
        }
        // entity edits the script queued go out, as in the QtScript engine's loop
        auto packetSender = entityScriptingInterface->getEntityPacketSender();
        if (packetSender->serversExist()) {
            packetSender->releaseQueuedMessages();
            if (!packetSender->isThreaded()) {
                packetSender->process();
            }
        }
        qint64 nowUsecs = usecTimestampNow();
        if (_emitScriptUpdates() && _lastUpdate < nowUsecs) {
            float deltaTime = float(nowUsecs - _lastUpdate) / float(USECS_PER_SECOND);
            auto before = clock::now();
            ++_callDepth;
            emit update(deltaTime);
            --_callDepth;
            _updateMicroseconds += std::chrono::duration<double, std::micro>(clock::now() - before).count();
            ++_frames;
        }
        _lastUpdate = nowUsecs;
        if (thisFrame % SCRIPT_FPS == 0) {
            // about once a second: the objects the script let go of while they were busy, deleted once they are not
            _objects->sweepLingering();
        }
    }
}

void WasmScriptEngine::stopInstance(const ModuleInstancePointer& instance) {
    if (instance && instance->running && instance->host) {
        QString error;
        ++_callDepth;
        instance->host->callScriptStop(error);
        --_callDepth;
    }
    if (instance) {
        instance->running = false;
    }
}

void WasmScriptEngine::stopAll() {
    scriptInfoMessage("WebAssembly script engine stopping:" + getFilename());
    stopTimers();
    {
        // a stop that found a module inside a call was for that call: its handlers still run. Not past the deadline,
        // and not for a world that was left, which gets nothing more done
        std::lock_guard<std::mutex> lock(_instancesMutex);
        _scriptEndingBegun = true;
        if (_stopLetCallFinish) {
            // the call the stop found running: finished, or ended at the deadline (or by its world left)
            bool ended = _startEndedByStop;
            forEachInstance([&ended](WasmInstance& instance) { ended = ended || instance.isStopRequested(); });
            qCDebug(scriptengine).nospace() << "the call running at the stop of " << getFilename()
                                            << (ended ? " was ended at its deadline or by its world left, "
                                                      : " finished within its deadline, ")
                                            << MAX_SCRIPT_ENDING_TIME_MS - endingTimeLeftMs() << " ms after the stop";
        }
        if (!_endingDeadlinePassed && !worldWasLeft()) {
            forEachInstance([](WasmInstance& instance) { instance.resumeAfterStop(); });
        }
    }
    // the signal first, while the modules can still answer it; then their own stops; the entity scripts'
    // modules before the main one, which may host them
    ++_callDepth;
    emit scriptEnding();
    --_callDepth;
    // a copy: a module's stop is its code, and the list is not walked while it may change
    const QList<ModuleInstancePointer> entityModules = _entityModules.values();
    for (const ModuleInstancePointer& instance : entityModules) {
        stopInstance(instance);
    }
    stopInstance(_main);
    _relay->disconnectAll();
    _callbackHandlers.clear();
    _entityHosts.clear();
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        _entityModules.clear();
        _retiredModules.clear();
        _main.reset();
    }
}

void WasmScriptEngine::forEachInstance(const std::function<void(WasmInstance&)>& action) {
    for (const ModuleInstancePointer& instance : _starting) {
        if (instance->instance) {
            action(*instance->instance);
        }
    }
    if (_main && _main->instance) {
        action(*_main->instance);
    }
    for (const ModuleInstancePointer& instance : _entityModules) {
        if (instance->instance) {
            action(*instance->instance);
        }
    }
}

void WasmScriptEngine::onModuleFailure(const ModuleInstancePointer& instance, const QString& entry, const QString& error) {
    if (instance && instance->retired) {
        return;     // stopped for good already, with its reason said: what its last calls end with is no news
    }
    const QString name = instance ? instance->name : getFilename();
    if (instance && instance->instance && instance->instance->isStopAsked()) {
        // a stop requested from another thread interrupted a call: what was asked for, not a failure. Known by the
        // instance's own record of the stop, never by what the failure says. An instance that is not retired and has
        // a stop asked of it means the engine itself is stopping: the engine's own stop asks every instance
        // (stopInstances), and the two stops of one instance alone (retireEntityModule, and the start-failure path
        // below) mark it retired first, which returns above. A new stop of one instance must mark it retired first too
        qCDebug(scriptengine) << name << "interrupted in" << entry << "by a stop";
        _isStopping = true;
        if (!_isFinished) {
            _isFinished = true;
            emit runningStateChanged();
        }
        return;
    }
    if (instance && instance != _main) {
        // an entity script's module failed: that module stops, the engine and the other scripts run on
        // a started entity module is released too (its memory counts until then); one still starting ends in makeInstance
        if (retireEntityModule(instance, QString("its module failed in %1: %2").arg(entry, error))) {
            scriptErrorMessage(QString("%1 failed in %2: %3 (its entity scripts are stopped)").arg(name, entry, error));
            return;
        }
        // not a listed entity module (its failure came inside its own start), or the engine is stopping: it is
        // stopped for good all the same, and nothing new enters it, whoever still holds a callback of its
        scriptErrorMessage(QString("%1 failed in %2: %3 (its entity scripts are stopped)").arg(name, entry, error));
        instance->retired = true;
        instance->running = false;
        if (instance->instance) {
            instance->instance->requestStop();
        }
        return;
    }
    scriptErrorMessage(QString("%1 failed in %2: %3 (the script is stopped)").arg(name, entry, error));
    _isStopping = true;
    if (!_isFinished) {
        _isFinished = true;
        emit runningStateChanged();
    }
}

void WasmScriptEngine::onCallTimeLimit(const ModuleInstancePointer& instance, const QString& entry, const QString& entity,
                                       const QString& reason) {
    if (instance && instance->retired) {
        return;
    }
    if (!entity.isEmpty()) {
        const EntityItemID entityID { QUuid(entity) };
        // the entity script stopped is one the interrupted module runs
        if (!entityID.isNull() && hasEntityScriptDetails(entityID) && instance && _entityHosts.value(entityID).lock() == instance) {
            stopEntityScript(entityID, QString("%1, in %2: the entity script is stopped").arg(reason, entry));
            return;
        }
    }
    if (instance && instance != _main) {
        // an entity script module that names none of its own entity scripts as the one running: the module stops,
        // with all its entity scripts
        onModuleFailure(instance, entry, reason);
        return;
    }
    if (_isEntitiesEngine) {
        // outside any entity script (the guest's own code, a handler nobody owns): the call ended; nothing to stop
        scriptErrorMessage(QString("%1, in %2, outside any entity script: the call was abandoned").arg(reason, entry));
        return;
    }
    // the script itself ran away: it stops, as a failure stops it
    onModuleFailure(instance, entry, reason);
}

void WasmScriptEngine::stopEntityScript(const EntityItemID& entityID, const QString& errorInfo) {
    EntityScriptDetails details;
    if (!getEntityScriptDetails(entityID, details)) {
        return;
    }
    const QString name = details.definingSandboxURL.isEmpty() ? QString("entity script") : details.definingSandboxURL.toString();
    scriptErrorMessage(QString("%1 (%2): %3").arg(name, entityID.toString(), errorInfo));
    std::weak_ptr<ModuleInstance> host = _entityHosts.value(entityID);
    _entityHosts.remove(entityID);
    _callbackHandlers.remove(entityID);
    _stoppedByTimeLimit.insert(entityID, details.scriptText);
    EntityScriptDetails stopped;
    stopped.scriptText = details.scriptText;
    stopped.definingSandboxURL = details.definingSandboxURL;
    stopped.status = EntityScriptStatus::ERROR_RUNNING_SCRIPT;
    stopped.errorInfo = errorInfo;
    stopped.lastModified = QDateTime::currentMSecsSinceEpoch();
    setEntityScriptDetails(entityID, stopped);
    // the guest's record of the script (its object, timers, handlers and callbacks) goes through entity_unload once
    // the interrupted call has unwound: queued, since this may run inside that call's own report
    QMetaObject::invokeMethod(this, [this, entityID, host] {
        ModuleInstancePointer instance = host.lock();
        if (isStopping() || !instance || !instance->running || !instance->host || !instance->instance->hasExport(ENTITY_UNLOAD_EXPORT)) {
            return;
        }
        QVariantMap payload;
        payload["entity"] = entityID.toString();
        QVariant result;
        QString error;
        ++_callDepth;
        instance->host->callWithPayload(ENTITY_UNLOAD_EXPORT, payload, result, error);
        --_callDepth;
    }, Qt::QueuedConnection);
}

void WasmScriptEngine::stop(bool marshal) {
    quint64 notStoppedYet = 0;
    _firstStopTime.compare_exchange_strong(notStoppedYet, usecTimestampNow());
    _isStopping = true;
    if (marshal) {
        QMetaObject::invokeMethod(this, "stop");
        return;
    }
    if (!_isFinished) {
        _isFinished = true;
        emit runningStateChanged();
    }
    if (QThread::currentThread() != thread()) {
        // every module, inside a call or not: one may begin at any moment, and a call through a signal's handler is
        // not one the engine counts. A world that was left gets nothing more done: its call ends now, and its
        // scriptEnding handlers run no more. Otherwise a call running now may finish what it is doing, for
        // MAX_STOPPED_CALL_TIME_MS from the first stop, and no new call begins; the world left meanwhile ends it at
        // once. stopAll lets the handlers in, which then have until the deadline in waitTillDoneRunning
        std::lock_guard<std::mutex> lock(_instancesMutex);
        stopInstances();
    }
}

// stop()'s part for the modules; the caller holds _instancesMutex
void WasmScriptEngine::stopInstances() {
    if (worldWasLeft()) {
        forEachInstance([](WasmInstance& instance) { instance.requestStop(); });
    } else if (!_scriptEndingBegun) {
        const int leftMs = std::max(0, endingTimeLeftMs() - (MAX_SCRIPT_ENDING_TIME_MS - MAX_STOPPED_CALL_TIME_MS));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(leftMs);
        const int world = getWorldId();
        bool inCall = _callDepth > 0;
        forEachInstance([deadline, world, &inCall](WasmInstance& instance) {
            instance.requestStopAfter(deadline, world);
            inCall = inCall || instance.isInCall();
        });
        _stopLetCallFinish = _stopLetCallFinish || inCall;  // for stopAll's line: a call was running at the stop
    }
}

int WasmScriptEngine::endingTimeLeftMs() const {
    const quint64 now = usecTimestampNow();
    const quint64 first = _firstStopTime;
    const quint64 usedMs = now > first ? (now - first) / USECS_PER_MSEC : 0;
    return MAX_SCRIPT_ENDING_TIME_MS - int(std::min<quint64>(usedMs, MAX_SCRIPT_ENDING_TIME_MS));
}

void WasmScriptEngine::interruptRunningCall() {
    stop();
    std::lock_guard<std::mutex> lock(_instancesMutex);
    _endingDeadlinePassed = true;
    forEachInstance([](WasmInstance& instance) { instance.requestStop(); });
}

void WasmScriptEngine::waitTillDoneRunning() {
    stop();
    auto workerThread = thread();
    if (workerThread == QThread::currentThread()) {
        qCWarning(scriptengine) << "WasmScriptEngine::waitTillDoneRunning called on the script's own thread:" << getFilename();
        return;
    }
    if (_isThreaded && workerThread && workerThread->isRunning()) {
        workerThread->quit();
        // While the script stops, its scriptEnding handlers may call objects of this thread with a blocking
        // invocation (a tablet button removed, a menu item): those calls, and only those (no user input, no
        // timers), are served here, so the handlers finish rather than wait on a thread that waits on them.
        auto waitServingCalls = [workerThread](int milliseconds) {
            QElapsedTimer elapsed;
            elapsed.start();
            while (!workerThread->wait(SHUTDOWN_POLL_MS)) {
                QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
                if (elapsed.elapsed() >= milliseconds) {
                    return false;
                }
            }
            return true;
        };
        // counted from the first stop: scripts stopped together, as at a quit, reach the deadline together, so the wait
        // on one after another adds nothing however many handlers are stuck
        int terminatedWaitMs = 0;
        bool stopped = waitServingCalls(endingTimeLeftMs());
        if (!stopped) {
            interruptRunningCall();
            stopped = waitServingCalls(MAX_SCRIPT_QUITTING_TIME_MS);
        }
        if (!stopped) {
            qCWarning(scriptengine) << "WebAssembly script engine did not stop, terminating its thread:" << getFilename();
            workerThread->terminate();
            // terminate() only asks: the thread ends when the system gets to it, and until then it can still run. The
            // caller goes on to take apart what the script used, so the thread is waited for here; no calls are served
            // for it any more. The wait has an end, so a thread the system can't end doesn't hold the quit for ever;
            // like the handlers' time it is counted from the first stop, so scripts stopped together share it, and each
            // has at least the short time a terminated thread takes to go.
            const quint64 first = _firstStopTime;
            const quint64 now = usecTimestampNow();
            const int usedMs = int(std::min<quint64>(now > first ? (now - first) / USECS_PER_MSEC : 0, INT_MAX / 2));
            const int allMs = MAX_SCRIPT_ENDING_TIME_MS + MAX_SCRIPT_QUITTING_TIME_MS + MAX_TERMINATED_THREAD_WAIT_MS;
            terminatedWaitMs = std::max(MIN_TERMINATED_THREAD_WAIT_MS, allMs - usedMs);
            stopped = workerThread->wait(terminatedWaitMs);
        }
        if (stopped) {
            scriptInfoMessage("Script Engine has stopped:" + getFilename());
        } else {
            qCWarning(scriptengine) << "WebAssembly script engine's thread is still running" << terminatedWaitMs
                                    << "ms after it was terminated; going on without it:" << getFilename();
        }
    }
}

// --- timers -------------------------------------------------------------------------------------------------------

int WasmScriptEngine::addTimer(const ScriptCallback& callback, int intervalMS, bool singleShot) {
    QSharedPointer<ScriptEngines> scriptEngines(_scriptEngines);
    if (!scriptEngines || scriptEngines->isStopped()) {
        scriptWarningMessage("Script.setTimeout() while shutting down is ignored... parent script:" + getFilename());
        return 0;
    }
    if (!callback.isValid()) {
        scriptWarningMessage("Script.setTimeout(): no callback given");
        return 0;
    }
    auto timer = new QTimer(this);
    timer->setSingleShot(singleShot);
    if (intervalMS < MIN_TIMEOUT_FOR_COARSE_TIMER) {
        timer->setTimerType(Qt::PreciseTimer);
    }
    const int id = _nextTimer++;
    connect(timer, &QTimer::timeout, this, [this, id] {
        auto found = _timers.find(id);
        if (found == _timers.end()) {
            return;
        }
        Timer entry = found.value();
        if (entry.singleShot) {
            _timers.erase(found);
            entry.timer->deleteLater();
        }
        if (!_isFinished && !worldWasLeft()) {
            // the callback knows its instance; it is called on this thread, the engine's (none for a world left)
            auto target = entry.callback.target.lock();
            if (target) {
                QVariant result;
                QString error;
                target->invoke(entry.callback.id, QVariantList(), result, error);
            }
        }
    });
    _timers.insert(id, Timer { timer, callback, singleShot });
    timer->start(intervalMS);
    return id;
}

void WasmScriptEngine::removeTimer(int id) {
    auto found = _timers.find(id);
    if (found == _timers.end()) {
        return;
    }
    found.value().timer->stop();
    found.value().timer->deleteLater();
    _timers.erase(found);
}

void WasmScriptEngine::stopTimers() {
    const QList<int> ids = _timers.keys();
    for (int id : ids) {
        removeTimer(id);
    }
}

int WasmScriptEngine::setTimeout(const ScriptCallback& callback, int timeoutMS) {
    return addTimer(callback, timeoutMS, true);
}

int WasmScriptEngine::setInterval(const ScriptCallback& callback, int intervalMS) {
    return addTimer(callback, intervalMS, false);
}

void WasmScriptEngine::clearTimeout(int timer) {
    removeTimer(timer);
}

void WasmScriptEngine::clearInterval(int timer) {
    removeTimer(timer);
}

// --- callbacks called from the host side -----------------------------------------------------------------------------

bool WasmScriptEngine::invokeCallback(const ModuleInstancePointer& instance, int32_t callback, const QVariantList& arguments,
                                      QVariant& result, QString& error) {
    if (!instance || !instance->running || !instance->host || _isFinished) {
        error = "the script is not running";
        return false;
    }
    ++_callDepth;
    bool ok = instance->host->callCallback(callback, arguments, result, error);
    --_callDepth;
    return ok;
}

void WasmScriptEngine::postCallback(const ModuleInstancePointer& instance, int32_t callback, const QVariantList& arguments) {
    if (instance && instance->running && instance->host && !_isFinished) {
        QString error;
        ++_callDepth;
        instance->host->deliverCallback(callback, arguments, error);
        --_callDepth;
    }
}

// --- entity scripts -------------------------------------------------------------------------------------------------

// Whether a world's .wasm scripts run (entity scripts on a client and on the server, a worn avatar's scripts): off
// unless DARKRIDE_WASM_ENTITY_SCRIPTS=1, for development. The visitor's own .wasm scripts and an agent's always run.
static bool wasmEntityScriptsEnabled() {
    static const bool enabled = qEnvironmentVariable("DARKRIDE_WASM_ENTITY_SCRIPTS") == "1";
    return enabled;
}

void WasmScriptEngine::loadEntityScript(const EntityItemID& entityID, const QString& entityScript, bool forceRedownload) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "loadEntityScript", Q_ARG(const EntityItemID&, entityID),
                                  Q_ARG(const QString&, entityScript), Q_ARG(bool, forceRedownload));
        return;
    }
    QSharedPointer<ScriptEngines> scriptEngines(_scriptEngines);
    if (isStopping() || !scriptEngines || scriptEngines->isStopped()) {
        return;
    }
    if (ScriptEngine::worldWasLeft()) {
        return;   // the world is over: nothing of it starts in this engine any more
    }
    // a script the time limit stopped stays stopped, with its error showing, until its entity names another script
    // or a reload is forced
    auto stopped = _stoppedByTimeLimit.find(entityID);
    if (stopped != _stoppedByTimeLimit.end()) {
        if (!forceRedownload && stopped.value() == entityScript) {
            return;
        }
        _stoppedByTimeLimit.erase(stopped);
    }
    // the same script asked for again while it loads or runs is the one under way: a second load would run the
    // script twice, as two objects with their own timers. Requests queue up while the engine is busy (a call that
    // runs long, a runaway until the limit stops it), and the first may have finished loading when the second comes.
    // A reload unloads the script first or is forced.
    EntityScriptDetails current;
    if (!forceRedownload && getEntityScriptDetails(entityID, current) && current.scriptText == entityScript &&
        (current.status == EntityScriptStatus::LOADING || current.status == EntityScriptStatus::RUNNING)) {
        return;
    }
    if (!hasEntityScriptDetails(entityID)) {
        updateEntityScriptStatus(entityID, EntityScriptStatus::PENDING, "...pending...");
    }
    EntityScriptDetails newDetails;
    newDetails.scriptText = entityScript;
    QString refusal = entityScriptRefusal(entityScript);
    if (refusal.isEmpty()) {
        refusal = ruleEntityScriptFetch(entityScript);
    }
    if (!refusal.isEmpty()) {
        newDetails.status = EntityScriptStatus::ERROR_LOADING_SCRIPT;
        newDetails.errorInfo = "not run: " + refusal;
        setEntityScriptDetails(entityID, newDetails);
        scriptWarningMessage(QString("entity script %1 (%2) %3").arg(entityScript, entityID.toString(), newDetails.errorInfo));
        return;
    }
    newDetails.status = EntityScriptStatus::LOADING;
    newDetails.definingSandboxURL = QUrl();   // the script's own address, once it runs (entityScriptReady)
    if (isWasmScript(entityScript) && !wasmEntityScriptsEnabled()) {
        // a module comes from wherever the entity's owner put it and speaks to the host directly, not through the
        // shim; until a module has an object table of its own, only JavaScript entity scripts run
        newDetails.status = EntityScriptStatus::ERROR_LOADING_SCRIPT;
        newDetails.errorInfo = "WebAssembly entity scripts are not enabled";
        setEntityScriptDetails(entityID, newDetails);
        scriptWarningMessage("A WebAssembly entity script is not run: " + entityScript +
                             " (DARKRIDE_WASM_ENTITY_SCRIPTS=1 enables them, for development)");
        return;
    }
    setEntityScriptDetails(entityID, newDetails);

    auto scriptCache = DependencyManager::get<ScriptCache>();
    QWeakPointer<ScriptEngine> weakRef(sharedFromThis());
    if (isWasmScript(entityScript)) {
        scriptCache->getScriptBytes(entityScript, [this, weakRef, entityID](const QString& url, const QByteArray& bytes, bool success, const QString& status) {
            QSharedPointer<ScriptEngine> strongRef(weakRef);
            if (!strongRef || isStopping()) {
                return;
            }
            executeOnScriptThread([=] { entityScriptReady(entityID, url, bytes, success, status); });
        }, forceRedownload);
    } else {
        scriptCache->getScriptContents(entityScript, [this, weakRef, entityID](const QString& url, const QString& contents, bool isURL, bool success, const QString& status) {
            QSharedPointer<ScriptEngine> strongRef(weakRef);
            if (!strongRef || isStopping()) {
                return;
            }
            // an embedded script (the text itself as the "URL") is named as the QtScript engine names it
            const QString name = isURL ? url : QString("about:EmbeddedEntityScript");
            executeOnScriptThread([=] { entityScriptReady(entityID, name, contents, success, status); });
        }, forceRedownload);
    }
}

// The script's module or text has arrived: a .wasm entity script gets (or shares) the instance of its module;
// a JavaScript one goes to the guest with its source. Then the contract's entity_load, preload, and the
// status for the entity's record.
void WasmScriptEngine::entityScriptReady(const EntityItemID& entityID, const QString& url, const QVariant& sourceOrBytes,
                                         bool success, const QString& status) {
    if (isStopping() || !hasEntityScriptDetails(entityID)) {
        return;
    }
    EntityScriptDetails newDetails;
    {
        EntityScriptDetails current;
        getEntityScriptDetails(entityID, current);
        newDetails.scriptText = current.scriptText;
    }
    auto setError = [&](const QString& errorInfo, EntityScriptStatus failure) {
        newDetails.errorInfo = errorInfo;
        newDetails.status = failure;
        setEntityScriptDetails(entityID, newDetails);
        scriptErrorMessage(QString("entity script %1 (%2): %3").arg(url, entityID.toString(), errorInfo));
    };
    if (!success) {
        setError("Failed to load script (" + status + ")", EntityScriptStatus::ERROR_LOADING_SCRIPT);
        return;
    }
    ModuleInstancePointer host;
    QVariantMap payload;
    payload["entity"] = entityID.toString();
    payload["url"] = url;
    QString error;
    if (sourceOrBytes.type() == QVariant::ByteArray) {
        host = entityModuleInstance(url, sourceOrBytes.toByteArray(), error);
        if (!host) {
            setError(error, EntityScriptStatus::ERROR_RUNNING_SCRIPT);
            return;
        }
    } else {
        host = _main;
        payload["source"] = sourceOrBytes.toString();
    }
    if (!host || !host->running || !host->host || !host->instance->hasExport(ENTITY_LOAD_EXPORT)) {
        setError(QString("%1 does not host entity scripts (no %2 export)").arg(host ? host->name : getFilename(), ENTITY_LOAD_EXPORT),
                 EntityScriptStatus::ERROR_RUNNING_SCRIPT);
        return;
    }
    QVariant result;
    ++_callDepth;
    bool ok = host->host->callWithPayload(ENTITY_LOAD_EXPORT, payload, result, error);
    --_callDepth;
    if (!ok) {
        setError(error, EntityScriptStatus::ERROR_RUNNING_SCRIPT);
        return;
    }
    if (HostInterface::isErrorRecord(result)) {
        setError(errorRecordMessage(result), EntityScriptStatus::ERROR_RUNNING_SCRIPT);
        return;
    }
    newDetails.status = EntityScriptStatus::RUNNING;
    newDetails.definingSandboxURL = QUrl(url);
    setEntityScriptDetails(entityID, newDetails);
    _entityHosts[entityID] = host;
    callEntityScriptMethod(entityID, "preload");
    emit entityScriptPreloadFinished(entityID);
}

// The instance of a .wasm entity script's module: one per URL, shared by the entities that run it.
WasmScriptEngine::ModuleInstancePointer WasmScriptEngine::entityModuleInstance(const QString& url, const QByteArray& bytes, QString& error) {
    auto found = _entityModules.find(url);
    if (found != _entityModules.end() && found.value()->running) {
        return found.value();
    }
    // refused before the module is compiled: an entity whose script did not start asks again whenever it changes
    error = entityModuleRefusal(url);
    if (!error.isEmpty()) {
        return nullptr;
    }
    std::shared_ptr<WasmModule> module = runtime()->compile(bytes, error);
    if (!module) {
        error = "cannot compile " + url + ": " + error;
        return nullptr;
    }
    return entityModuleInstance(url, module, error);
}

QString WasmScriptEngine::entityModuleRefusal(const QString& url) const {
    if (_stoppedForMemory.contains(url)) {
        return url + " is " + MEMORY_TOTAL_NOT_STARTED_AGAIN;
    }
    if (entityModulesMemory() >= ENTITY_MODULES_MEMORY_TOTAL) {
        return url + " is " + MEMORY_TOTAL_NOT_STARTED;
    }
    // one it replaces (stopped, same address) is still held until the new one is in its place: it counts
    if (entityModulesHeld() >= MAX_ENTITY_MODULES) {
        return url + " is " + MODULE_COUNT_NOT_STARTED;
    }
    return QString();
}

WasmScriptEngine::ModuleInstancePointer WasmScriptEngine::entityModuleInstance(const QString& url, const std::shared_ptr<WasmModule>& module,
                                                                              QString& error) {
    auto found = _entityModules.find(url);
    if (found != _entityModules.end() && found.value()->running) {
        return found.value();
    }
    error = entityModuleRefusal(url);
    if (!error.isEmpty()) {
        return nullptr;
    }
    WasmInstance::Limits limits;  // a module's own limits, not the engine's (the guest hosts many scripts; a module hosts its own)
    limits.memoryBytes = ENTITY_MODULE_MEMORY_LIMIT;
    ModuleInstancePointer instance = makeInstance(url, module, limits, error, true);
    if (!instance) {
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        _entityModules[url] = instance;
        handOver(instance);
    }
    return instance;
}

qint64 WasmScriptEngine::entityModulesMemory() const {
    qint64 held = 0;
    for (const ModuleInstancePointer& instance : _entityModules) {
        held += qint64(instance->heldMemory);
    }
    for (const ModuleInstancePointer& instance : _starting) {
        if (instance->entityModule) {
            held += qint64(instance->heldMemory);
        }
    }
    for (const ModuleInstancePointer& instance : _retiredModules) {
        if (instance->instance && instance->instance->isInCall()) {
            held += qint64(instance->heldMemory);
        }
    }
    return held;
}

int WasmScriptEngine::entityModulesHeld() const {
    int held = int(_entityModules.size()) + int(_retiredModules.size());
    for (const ModuleInstancePointer& instance : _starting) {
        if (instance->entityModule) {
            ++held;
        }
    }
    return held;
}

// On the engine's thread, as every call into a module is (the lists change on this thread only). Most calls change
// nothing: one read of the module's memory size and a compare.
void WasmScriptEngine::noteModuleMemory(ModuleInstance* module) {
    const size_t held = module->instance ? module->instance->memorySize() : 0;
    if (held == module->heldMemory) {
        return;
    }
    module->heldMemory = held;
    // nothing is decided by what a stopped module still does on its way out, nor once the engine is stopping
    if (module->retired || module->overMemoryTotal || isStopping()) {
        return;
    }
    // one sum, and each module stopped below is taken off it at once: what it held is on its way out, also while a
    // call of its is still on the stack (it called the host, and the host ran the script that grew)
    qint64 total = entityModulesMemory();
    while (total > ENTITY_MODULES_MEMORY_TOTAL) {
        // the started module holding the most; the one that just grew when it holds as much
        ModuleInstancePointer largest;
        bool growerStarted = false;
        for (const ModuleInstancePointer& candidate : _entityModules) {
            if (!candidate->running) {
                continue;
            }
            const bool isGrower = candidate.get() == module;
            growerStarted = growerStarted || isGrower;
            if (!largest || candidate->heldMemory > largest->heldMemory ||
                (isGrower && candidate->heldMemory == largest->heldMemory)) {
                largest = candidate;
            }
        }
        if (!growerStarted && (!largest || module->heldMemory >= largest->heldMemory)) {
            module->overMemoryTotal = true;     // still in its start, and the largest: makeInstance ends its start
            return;
        }
        if (!largest || !retireEntityModule(largest, MEMORY_TOTAL_STOPPED)) {
            return;
        }
        total -= qint64(largest->heldMemory);
        largest->overMemoryTotal = true;
        _stoppedForMemory.insert(largest->name);
        scriptErrorMessage(largest->name + " is " + MEMORY_TOTAL_STOPPED);
    }
}

// May run inside a call of the module itself (after one of its calls returned, or from its failure's report): it
// only marks and unlists here; the instance is deleted from the event loop, once none of its calls is on the stack.
bool WasmScriptEngine::retireEntityModule(const ModuleInstancePointer& instance, const QString& errorInfo) {
    if (!instance || !instance->entityModule || instance->retired || isStopping()) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        auto listed = _entityModules.end();
        for (auto it = _entityModules.begin(); it != _entityModules.end(); ++it) {
            if (it.value() == instance) {
                listed = it;
                break;
            }
        }
        if (listed == _entityModules.end()) {
            return false;
        }
        _entityModules.erase(listed);
        _retiredModules.push_back(instance);
    }
    instance->retired = true;
    instance->running = false;
    // whatever of its is still on the stack ends at its next check, and nothing new enters it
    if (instance->instance) {
        instance->instance->requestStop();
    }
    // its entity scripts: an error with the reason; their handlers go (their callbacks would find no module)
    QList<EntityItemID> entities;
    for (auto it = _entityHosts.constBegin(); it != _entityHosts.constEnd(); ++it) {
        if (it.value().lock() == instance) {
            entities.append(it.key());
        }
    }
    for (const EntityItemID& entityID : entities) {
        _entityHosts.remove(entityID);
        _callbackHandlers.remove(entityID);
        EntityScriptDetails details;
        if (getEntityScriptDetails(entityID, details)) {
            EntityScriptDetails stopped;
            stopped.scriptText = details.scriptText;
            stopped.definingSandboxURL = details.definingSandboxURL;
            stopped.status = EntityScriptStatus::ERROR_RUNNING_SCRIPT;
            stopped.errorInfo = errorInfo;
            stopped.lastModified = QDateTime::currentMSecsSinceEpoch();
            setEntityScriptDetails(entityID, stopped);
        }
    }
    QTimer::singleShot(0, this, [this] { releaseRetiredModules(); });
    return true;
}

void WasmScriptEngine::releaseRetiredModules() {
    std::vector<ModuleInstancePointer> released;
    bool waiting = false;
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        for (auto it = _retiredModules.begin(); it != _retiredModules.end();) {
            if ((*it)->instance && (*it)->instance->isInCall()) {
                waiting = true;     // under a wait inside one of its own calls (a blocking request): later
                ++it;
            } else {
                released.push_back(*it);
                it = _retiredModules.erase(it);
            }
        }
    }
    released.clear();   // the instances and their memory go here, outside the lock
    if (waiting) {
        QTimer::singleShot(RETIRED_MODULE_RETRY_MS, this, [this] { releaseRetiredModules(); });
    }
}

WasmScriptEngine::ModuleInstancePointer WasmScriptEngine::instanceForEntity(const EntityItemID& entityID) const {
    auto found = _entityHosts.find(entityID);
    return found == _entityHosts.end() ? nullptr : found.value().lock();
}

void WasmScriptEngine::unloadEntityScript(const EntityItemID& entityID, bool shouldRemoveFromMap) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "unloadEntityScript", Q_ARG(const EntityItemID&, entityID), Q_ARG(bool, shouldRemoveFromMap));
        return;
    }
    if (shouldRemoveFromMap) {
        _stoppedByTimeLimit.remove(entityID);
    }
    EntityScriptDetails oldDetails;
    if (!getEntityScriptDetails(entityID, oldDetails)) {
        return;
    }
    if (isEntityScriptRunning(entityID)) {
        callEntityScriptMethod(entityID, "unload");
        ModuleInstancePointer host = instanceForEntity(entityID);
        if (host && host->running && host->host && host->instance->hasExport(ENTITY_UNLOAD_EXPORT)) {
            QVariantMap payload;
            payload["entity"] = entityID.toString();
            QVariant result;
            QString error;
            ++_callDepth;
            host->host->callWithPayload(ENTITY_UNLOAD_EXPORT, payload, result, error);
            --_callDepth;
        }
    }
    _entityHosts.remove(entityID);
    if (shouldRemoveFromMap) {
        {
            QWriteLocker locker { &_entityScriptsLock };
            _entityScripts.remove(entityID);
        }
        emit entityScriptDetailsUpdated();
    } else if (oldDetails.status != EntityScriptStatus::UNLOADED) {
        EntityScriptDetails newDetails;
        newDetails.status = EntityScriptStatus::UNLOADED;
        newDetails.lastModified = QDateTime::currentMSecsSinceEpoch();
        newDetails.scriptText = oldDetails.scriptText;
        setEntityScriptDetails(entityID, newDetails);
    }
}

void WasmScriptEngine::unloadAllEntityScripts(bool blockingCall) {
    if (QThread::currentThread() != thread()) {
        if (blockingCall) {
            waitForEntityScriptsToUnload();
        } else {
            QMetaObject::invokeMethod(this, "unloadAllEntityScripts", Qt::QueuedConnection, Q_ARG(bool, false));
        }
        return;
    }
    QList<EntityItemID> keys;
    {
        QReadLocker locker { &_entityScriptsLock };
        keys = _entityScripts.keys();
    }
    for (const EntityItemID& entityID : keys) {
        unloadEntityScript(entityID);
    }
    {
        QWriteLocker locker { &_entityScriptsLock };
        _entityScripts.clear();
    }
    _entityHosts.clear();
    emit entityScriptDetailsUpdated();
}

QVariantMap WasmScriptEngine::consoleEvaluate(const QString& code) {
    QVariantMap shown { { "error", true } };
    ModuleInstancePointer main;
    {
        std::lock_guard<std::mutex> lock(_instancesMutex);
        main = _main;
    }
    if (!_runsJavaScript) {
        shown["text"] = QString("the console runs JavaScript; %1 is a WebAssembly module").arg(getFilename());
        return shown;
    }
    if (!main || !main->running || !main->host) {
        shown["text"] = QString("%1 isn't running").arg(getFilename());
        return shown;
    }
    if (!main->instance->hasExport(CONSOLE_EVAL_EXPORT)) {
        shown["text"] = "this build's JavaScript guest has no console (it needs revision 6 or later)";
        return shown;
    }
    QVariant result;
    QString error;
    ++_callDepth;
    const bool called = main->host->callWithPayload(CONSOLE_EVAL_EXPORT, QVariant(code), result, error);
    --_callDepth;
    if (!called || !result.canConvert<QVariantMap>()) {
        shown["text"] = error.isEmpty() ? QString("the line didn't run") : error;
        return shown;
    }
    return result.toMap();
}

// A method of an entity's script, through the contract's entity_call: the arguments are the entity's id and
// what the caller gives (a list of strings, a pointer event, another entity and a collision).
void WasmScriptEngine::callEntityMethod(const EntityItemID& entityID, const QString& methodName, const QVariantList& arguments,
                                        const QUuid& remoteCallerID) {
    if (!isEntityScriptRunning(entityID)) {
        return;
    }
    ModuleInstancePointer host = instanceForEntity(entityID);
    if (!host || !host->running || !host->host || !host->instance->hasExport(ENTITY_CALL_EXPORT)) {
        return;
    }
    if (!remoteCallerID.isNull() && !(_runsJavaScript && host == _main)) {
        // a call from another computer reaches a module's method only when the module says so (entity_remote);
        // a module that does not say gets none. Only the JavaScript guest is passed by: it keeps each script's
        // remotelyCallable list itself.
        bool allowed = false;
        if (host->instance->hasExport(ENTITY_REMOTE_EXPORT)) {
            QVariantMap question;
            question["entity"] = entityID.toString();
            question["method"] = methodName;
            QVariant answer;
            QString error;
            ++_callDepth;
            allowed = host->host->callWithPayload(ENTITY_REMOTE_EXPORT, question, answer, error) && answer.toInt() == 1;
            --_callDepth;
        }
        if (!allowed) {
            // once per module and method, and at most MAX_REMOTE_REFUSALS_REPORTED in all: another computer may send
            // these as fast as it likes, with a new method name each time
            static const int MAX_REMOTE_REFUSALS_REPORTED = 64;
            const QString key = host->name + "\n" + methodName;
            if (_remoteRefusalsReported.size() < MAX_REMOTE_REFUSALS_REPORTED && !_remoteRefusalsReported.contains(key)) {
                _remoteRefusalsReported.insert(key);
                // the name is the other computer's own text: one line, nothing invisible, at most 80 code points
                scriptPrintedMessage("Method [ " + sanitizeTextOneLine(methodName, 80) + " ] not remotely callable.");
                if (_remoteRefusalsReported.size() == MAX_REMOTE_REFUSALS_REPORTED) {
                    scriptPrintedMessage("Further methods not remotely callable are not shown.");
                }
            }
            return;
        }
    }
    QVariantMap payload;
    payload["entity"] = entityID.toString();
    payload["method"] = methodName;
    payload["args"] = arguments;
    if (!remoteCallerID.isNull()) {
        payload["remoteCallerID"] = remoteCallerID.toString();
    }
    QVariant result;
    QString error;
    ++_callDepth;
    host->host->callWithPayload(ENTITY_CALL_EXPORT, payload, result, error);
    --_callDepth;
}

void WasmScriptEngine::callEntityScriptMethod(const EntityItemID& entityID, const QString& methodName, const QStringList& params,
                                              const QUuid& remoteCallerID) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "callEntityScriptMethod", Q_ARG(const EntityItemID&, entityID), Q_ARG(const QString&, methodName),
                                  Q_ARG(const QStringList&, params), Q_ARG(const QUuid&, remoteCallerID));
        return;
    }
    callEntityMethod(entityID, methodName, QVariantList { params }, remoteCallerID);
}

void WasmScriptEngine::callEntityScriptMethod(const EntityItemID& entityID, const QString& methodName, const PointerEvent& event) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "callEntityScriptMethod", Q_ARG(const EntityItemID&, entityID), Q_ARG(const QString&, methodName),
                                  Q_ARG(const PointerEvent&, event));
        return;
    }
    callEntityMethod(entityID, methodName, QVariantList { QVariant::fromValue(event) });
}

void WasmScriptEngine::callEntityScriptMethod(const EntityItemID& entityID, const QString& methodName, const EntityItemID& otherID,
                                              const Collision& collision) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "callEntityScriptMethod", Q_ARG(const EntityItemID&, entityID), Q_ARG(const QString&, methodName),
                                  Q_ARG(const EntityItemID&, otherID), Q_ARG(const Collision&, collision));
        return;
    }
    callEntityMethod(entityID, methodName, QVariantList { QVariant::fromValue(otherID), QVariant::fromValue(collision) });
}

// --- Script.addEventHandler for a module: the entity signals forwarded to guest functions ---------------------------

void WasmScriptEngine::connectEntityEventSignals() {
    if (_entityEventSignalsConnected) {
        return;
    }
    _entityEventSignalsConnected = true;
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    connect(entities.data(), &EntityScriptingInterface::deletingEntity, this, [this](const EntityItemID& entityID) {
        _callbackHandlers.remove(entityID);
    });
    auto single = [this](const QString& eventName) {
        return [this, eventName](const EntityItemID& entityID) {
            forwardEntityEvent(entityID, eventName, QVariantList { QVariant::fromValue(entityID) });
        };
    };
    auto pointer = [this](const QString& eventName) {
        return [this, eventName](const EntityItemID& entityID, const PointerEvent& event) {
            if (!EntityTree::areEntityClicksCaptured()) {
                forwardEntityEvent(entityID, eventName, QVariantList { QVariant::fromValue(entityID), QVariant::fromValue(event) });
            }
        };
    };
    connect(entities.data(), &EntityScriptingInterface::enterEntity, this, single("enterEntity"));
    connect(entities.data(), &EntityScriptingInterface::leaveEntity, this, single("leaveEntity"));
    connect(entities.data(), &EntityScriptingInterface::mousePressOnEntity, this, pointer("mousePressOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::mouseMoveOnEntity, this, pointer("mouseMoveOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::mouseReleaseOnEntity, this, pointer("mouseReleaseOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::clickDownOnEntity, this, pointer("clickDownOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::holdingClickOnEntity, this, pointer("holdingClickOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::clickReleaseOnEntity, this, pointer("clickReleaseOnEntity"));
    connect(entities.data(), &EntityScriptingInterface::hoverEnterEntity, this, pointer("hoverEnterEntity"));
    connect(entities.data(), &EntityScriptingInterface::hoverOverEntity, this, pointer("hoverOverEntity"));
    connect(entities.data(), &EntityScriptingInterface::hoverLeaveEntity, this, pointer("hoverLeaveEntity"));
    connect(entities.data(), &EntityScriptingInterface::collisionWithEntity, this,
            [this](const EntityItemID& idA, const EntityItemID& idB, const Collision& collision) {
                forwardEntityEvent(idA, "collisionWithEntity",
                                   QVariantList { QVariant::fromValue(idA), QVariant::fromValue(idB), QVariant::fromValue(collision) });
            });
}

void WasmScriptEngine::forwardEntityEvent(const EntityItemID& entityID, const QString& eventName, const QVariantList& arguments) {
    auto handlers = _callbackHandlers.find(entityID);
    if (handlers == _callbackHandlers.end()) {
        return;
    }
    const QList<ScriptCallback> callbacks = handlers.value().value(eventName);
    for (const ScriptCallback& callback : callbacks) {
        auto target = callback.target.lock();
        if (target) {
            QVariant result;
            QString error;
            target->invoke(callback.id, arguments, result, error);
        }
    }
}

void WasmScriptEngine::addEventHandler(const EntityItemID& entityID, const QString& eventName, const ScriptCallback& handler) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "addEventHandler", Q_ARG(const EntityItemID&, entityID), Q_ARG(const QString&, eventName),
                                  Q_ARG(const ScriptCallback&, handler));
        return;
    }
    if (!handler.isValid()) {
        return;
    }
    connectEntityEventSignals();
    _callbackHandlers[entityID][eventName].append(handler);
}

void WasmScriptEngine::removeEventHandler(const EntityItemID& entityID, const QString& eventName, const ScriptCallback& handler) {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "removeEventHandler", Q_ARG(const EntityItemID&, entityID), Q_ARG(const QString&, eventName),
                                  Q_ARG(const ScriptCallback&, handler));
        return;
    }
    auto handlers = _callbackHandlers.find(entityID);
    if (handlers == _callbackHandlers.end()) {
        return;
    }
    QList<ScriptCallback>& list = handlers.value()[eventName];
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].id == handler.id && list[i].target.lock() == handler.target.lock()) {
            list.removeAt(i);
            return;
        }
    }
}

// --- the Script API the JavaScript shim builds on -------------------------------------------------------------------

QVariantMap WasmScriptEngine::scriptSource() const {
    QVariantMap program;
    program["fileName"] = _fileNameString;
    // a world that was left gets no source, whichever of the two ways it is known by (the engine's own world, the
    // calling thread's): nothing of it is evaluated any more
    program["source"] = (worldWasLeft() || ScriptCaller::isRetired()) ? QString() : _scriptContents;
    return program;
}

// The plain values the hosts register (registerGlobalValue: TREE_SCALE, DriveKeys, PickType); a guest puts them on
// its global object under their names.
QVariantMap WasmScriptEngine::scriptGlobalValues() const {
    return _globalValues;
}

QString WasmScriptEngine::resolvePathFrom(const QString& path, const QString& parentUrl) const {
    QUrl url(path);
    // a full URL already, or a Windows path like "c:/"
    if (path.startsWith("/") || url.scheme().length() == 1) {
        url = QUrl::fromLocalFile(path);
    }
    if (!url.isRelative()) {
        return expandScriptUrl(url).toString();
    }
    QUrl parentURL(parentUrl);
    if (parentURL.isRelative()) {
        parentURL = QUrl(_fileNameString);
        if (parentURL.isRelative() && url.path().contains("/")) {
            parentURL = QUrl::fromLocalFile(_fileNameString);
        }
    }
    return expandScriptUrl(parentURL.resolved(url)).toString();
}

// Asked on the engine's own thread, inside the call (the main and the two lists change on this thread only).
WasmScriptEngine::Caller WasmScriptEngine::callingInstance(QUrl& moduleUrl) const {
    const HostInterface* caller = HostInterface::calling();
    if (!caller) {
        return Caller::None;
    }
    if (_main && _main->host.get() == caller) {
        return Caller::Main;
    }
    for (const ModuleInstancePointer& instance : _entityModules) {
        if (instance && instance->entityModule && instance->host.get() == caller) {
            moduleUrl = QUrl(instance->name);
            return Caller::EntityModule;
        }
    }
    for (const ModuleInstancePointer& instance : _starting) {   // its start is its code too
        if (instance && instance->host.get() == caller) {
            if (instance->entityModule) {
                moduleUrl = QUrl(instance->name);
                return Caller::EntityModule;
            }
            return Caller::Main;    // the main while it starts
        }
    }
    return Caller::Unknown;
}

QUrl WasmScriptEngine::verifiedSandbox(const QString& claimed) const {
    if (!_isEntitiesEngine) {
        return QUrl();      // a client script or an agent: the code is the engine's own, there is nothing to claim
    }
    // a .wasm entity script is one script in its own instance: its address is its origin, and it names no other.
    // Only the main (the JavaScript guest, which hosts many entity scripts) names the one running; a caller the
    // engine does not know names nothing
    QUrl module;
    switch (callingInstance(module)) {
        case Caller::EntityModule:
            return module.isEmpty() ? QUrl("about:Entities") : effectiveSandbox(module);
        case Caller::Unknown:
            return QUrl("about:Entities");
        case Caller::None:
        case Caller::Main:
            break;
    }
    if (claimed.isEmpty()) {
        return QUrl("about:Entities");
    }
    const QUrl url(claimed);
    if (url.scheme().toLower() == "about") {
        return url;         // about:EmbeddedEntityScript: an entity script given as code; never local
    }
    QReadLocker locker { &_entityScriptsLock };
    for (auto it = _entityScripts.constBegin(); it != _entityScripts.constEnd(); ++it) {
        if ((it->status == EntityScriptStatus::RUNNING || it->status == EntityScriptStatus::LOADING) &&
            it->definingSandboxURL == url) {
            return effectiveSandbox(url);   // and what its rights are in this world
        }
    }
    return QUrl("about:Entities");
}

QUrl WasmScriptEngine::verifiedScriptOrigin(const QString& claimed) const {
    if (!_isEntitiesEngine) {
        return currentScriptOrigin();   // the claim is not needed: the script is the engine's own file
    }
    return verifiedSandbox(claimed);
}

QVariantMap WasmScriptEngine::resolveInclude(const QString& file, const QString& parentUrl, const QString& sandboxUrl) {
    QVariantMap result;
    const QUrl sandbox = verifiedSandbox(sandboxUrl);
    QString normalized = DependencyManager::get<ResourceManager>()->normalizeURL(file);
    QUrl thisURL;
    bool isStandardLibrary = false;
    if (normalized.startsWith("/~/")) {
        thisURL = expandScriptUrl(QUrl::fromLocalFile(expandScriptPath(normalized)));
        if (!ScriptNetworkPolicy::isAppScript(thisURL)) {
            result["reason"] = "outside of standard libraries";
            return result;
        }
        isStandardLibrary = true;
    } else {
        thisURL = QUrl(resolvePathFrom(normalized, parentUrl));
        // judged by the address the download ends at: the mapped prefixes applied until it settles (the script cache
        // and the request apply them again)
        thisURL = DependencyManager::get<ResourceManager>()->settledURL(thisURL);
        if (thisURL.isEmpty()) {
            result["reason"] = "an address whose mapped prefixes never settle";
            return result;
        }
    }
    bool disallowOutsideFiles = thisURL.isLocalFile() && !isStandardLibrary && !sandbox.isLocalFile();
    if (disallowOutsideFiles && !PathUtils::isDescendantOf(thisURL, sandbox)) {
        result["reason"] = "outside of original entity script " + sandbox.toString();
        return result;
    }
    // one of the app's own scripts (canonical, inside its scripts folder) is no request to the network
    if (networkRuled() && !(thisURL.isLocalFile() && ScriptNetworkPolicy::isAppScript(thisURL))) {
        // the network rule for a script's own requests: an include's download is a request too
        const QUrl origin = ruledOrigin(sandbox.isEmpty() ? currentScriptOrigin() : sandbox);
        QString reason;
        if (!ScriptNetworkPolicy::decideBlocking(thisURL, origin, reason, worldIsLocal())) {
            result["reason"] = ScriptNetworkPolicy::refusalLine(origin, thisURL, reason);
            return result;
        }
    }
    result["url"] = thisURL.toString();
    return result;
}

// Script.require.resolve's rules, as the QtScript engine's _requireResolve has them, with the error returned
// in the record (the guest throws it).
QVariantMap WasmScriptEngine::resolveModule(const QString& moduleId, const QString& relativeTo, const QString& parentUrl,
                                            const QString& sandboxUrl) {
    QVariantMap result;
    const QUrl sandbox = verifiedSandbox(sandboxUrl);
    QString displayId = moduleId.length() > MAX_DEBUG_VALUE_LENGTH ? moduleId.left(MAX_DEBUG_VALUE_LENGTH) + "..." : moduleId;
    auto fail = [&](const QString& details, const QString& type = QString("Error")) {
        result["error"] = QString("Cannot find module '%1' (%2)").arg(displayId, details);
        result["type"] = type;
        return result;
    };
    QUrl url(moduleId);
    int idLength = url.toString().length();
    if (idLength < 1 || idLength > MAX_MODULE_ID_LENGTH) {
        return fail(QString("rejecting invalid module id size (%1 chars [1,%2])").arg(idLength).arg(MAX_MODULE_ID_LENGTH), "RangeError");
    }
    QRegularExpression qualified("^\\w+:|^/|^[.]{1,2}(/|$)");
    QUrl defaultScriptsLoc = PathUtils::defaultScriptsLocation();
    if (!relativeTo.isEmpty()) {
        url = QUrl(relativeTo).resolved(moduleId);
        url = QUrl(resolvePathFrom(url.toString(), parentUrl));
    } else if (qualified.match(moduleId).hasMatch()) {
        url = QUrl(resolvePathFrom(moduleId, parentUrl));
    } else {
        // a "system" module, by bare name
        url = defaultScriptsLoc;
        url.setPath(QString("%1/modules/%2.js").arg(defaultScriptsLoc.path(), moduleId));
        if (!QFileInfo(url.toLocalFile()).isFile()) {
            if (!moduleId.contains("./")) {
                QUrl unanchoredUrl(resolvePathFrom("./" + moduleId, parentUrl));
                if (QFileInfo(unanchoredUrl.toLocalFile()).isFile()) {
                    return fail(QString("relative module ids must be anchored; use './%1' instead").arg(moduleId));
                }
            }
            return fail("system module not found");
        }
    }
    if (url.isRelative()) {
        return fail("could not resolve module id");
    }
    // judged by the address the download ends at: the mapped prefixes applied until it settles
    url = DependencyManager::get<ResourceManager>()->settledURL(url);
    if (url.isEmpty()) {
        return fail("an address whose mapped prefixes never settle");
    }
    if (url.isLocalFile()) {
        QFileInfo file(url.toLocalFile());
        QUrl canonical = url;
        if (file.exists()) {
            canonical.setPath(file.canonicalFilePath());
        }
        bool disallowOutsideFiles = !ScriptNetworkPolicy::isAppScript(canonical) && !sandbox.isLocalFile();
        if (disallowOutsideFiles && !PathUtils::isDescendantOf(canonical, sandbox)) {
            return fail(QString("path '%1' outside of origin script '%2' '%3'")
                            .arg(PathUtils::stripFilename(url), PathUtils::stripFilename(sandbox), canonical.toString()));
        }
        if (!file.exists()) {
            return fail("path does not exist: " + url.toLocalFile());
        }
        if (!file.isFile()) {
            return fail("path is not a file: " + url.toLocalFile());
        }
    }
    // one of the app's own scripts (canonical, inside its scripts folder) is no request to the network
    if (networkRuled() && !(url.isLocalFile() && ScriptNetworkPolicy::isAppScript(url))) {
        // the network rule for a script's own requests: a module's download is a request too (a JSON module comes
        // back to the script as data)
        const QUrl origin = ruledOrigin(sandbox.isEmpty() ? currentScriptOrigin() : sandbox);
        QString reason;
        if (!ScriptNetworkPolicy::decideBlocking(url, origin, reason, worldIsLocal())) {
            scriptWarningMessage(ScriptNetworkPolicy::refusalLine(origin, url, reason));
            return fail("Refused: " + reason);
        }
    }
    result["url"] = url.toString();
    return result;
}

// The text of a script through the cache, waited for on this thread (an event loop, as the QtScript engine's
// include and require wait), with a stop seen in time.
QVariantMap WasmScriptEngine::fetchScript(const QString& url, bool forceDownload, const QString& sandboxUrl) {
    // the loader's signal can still come after this returns (a stop ends the wait early, and the reply's events are
    // queued ahead of the loader's deletion), so the result lives on the heap and the loader is disconnected first
    auto result = std::make_shared<QVariantMap>();
    (*result)["url"] = url;
    (*result)["success"] = false;
    if (isStopping()) {
        (*result)["status"] = "Stopped";
        return *result;
    }
    // what include and require may read is decided here as well as where their URLs are resolved: this method is
    // reachable by name too
    // judged by the address the download ends at: the mapped prefixes applied until it settles
    const QUrl target = DependencyManager::get<ResourceManager>()->settledURL(QUrl(url));
    const QUrl sandbox = verifiedSandbox(sandboxUrl);
    const QUrl origin = sandbox.isEmpty() ? currentScriptOrigin() : sandbox;
    QString reason;
    if (target.isEmpty()) {
        reason = "an address whose mapped prefixes never settle";
    }
    if (target.isLocalFile() || target.scheme().toLower() == "qrc") {
        // Script.include's rule for a file of this machine: the app's own scripts, any file for a script that is
        // itself a local file (or the engine's own code), a file under the entity script's own folder
        const bool standardLibrary = target.isLocalFile() && ScriptNetworkPolicy::isAppScript(target);
        const bool ownCode = sandbox.isEmpty() && !_isEntitiesEngine;
        if (!standardLibrary && !ownCode && !sandbox.isLocalFile() && !PathUtils::isDescendantOf(target, sandbox)) {
            reason = "a file of this machine outside the script's own place";
        }
    }
    // one of the app's own scripts (canonical, inside its scripts folder) is no request to the network
    const bool appScript = target.isLocalFile() && ScriptNetworkPolicy::isAppScript(target);
    if (reason.isEmpty() && networkRuled() && !appScript &&
        !ScriptNetworkPolicy::decideBlocking(target, ruledOrigin(origin), reason, worldIsLocal())) {
        // the network rule for a script's own requests
    }
    if (!reason.isEmpty()) {
        scriptWarningMessage(ScriptNetworkPolicy::refusalLine(origin, target, reason));
        (*result)["status"] = "Refused";
        return *result;
    }
    auto scriptCache = DependencyManager::get<ScriptCache>();
    if (forceDownload) {
        scriptCache->deleteScript(url);
    }
    if (networkRuled() && !appScript) {
        // the download goes to the address judged (each hop judged again)
        scriptCache->ruleFetch(target, ruledOrigin(origin), worldIsLocal());
    }
    BatchLoader* loader = new BatchLoader(QList<QUrl>({ QUrl(url) }));
    connect(loader, &BatchLoader::finished, this, [this, url, result](const QMap<QUrl, QString>& data, const QMap<QUrl, QString>& status) {
        if (isStopping() || worldWasLeft()) {
            (*result)["status"] = "Stopped";
            return;
        }
        QString contents = data[QUrl(url)];
        (*result)["status"] = status[QUrl(url)];
        (*result)["success"] = !contents.isNull() && ScriptCache::isSuccessStatus(status[QUrl(url)]);
        (*result)["contents"] = contents;
    });
    connect(this, &QObject::destroyed, loader, &QObject::deleteLater);
    const int MAX_RETRIES = 1;
    loader->start(MAX_RETRIES);
    if (!loader->isFinished()) {
        QEventLoop loop;
        QTimer monitor;
        connect(loader, &BatchLoader::finished, &loop, &QEventLoop::quit);
        connect(&monitor, &QTimer::timeout, this, [this, &loop] {
            if (isStopping() || worldWasLeft()) {
                loop.exit(-1);
            }
        });
        monitor.start(500);
        loop.exec();
    }
    disconnect(loader, nullptr, this, nullptr);
    loader->deleteLater();
    return *result;
}

bool WasmScriptEngine::dumpApi(const QString& path, const QVariantMap& globals) {
    QJsonObject root;
    root["context"] = getContext();
    root["type"] = getTypeAsString();
    root["fileName"] = _fileNameString;
    root["engine"] = _runsJavaScript ? "JavaScript on WebAssembly" : "WebAssembly";
    root["globals"] = QJsonObject::fromVariantMap(globals);
    const QString fileName = dumpApiFile(path, _testApiOn);
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        scriptWarningMessage("Script.dumpApi: cannot write " + fileName);
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    scriptInfoMessage("Script.dumpApi wrote " + fileName);
    return true;
}

// --- statistics -----------------------------------------------------------------------------------------------------

QVariantMap WasmScriptEngine::statistics() const {
    QVariantMap stats;
    stats["frames"] = qulonglong(_frames);
    stats["updateMeanMicroseconds"] = _frames ? _updateMicroseconds / double(_frames) : 0.0;
    stats["timers"] = _timers.size();
    stats["objects"] = _objects->size();
    stats["connections"] = _relay->connectionCount();
    stats["entityModules"] = _entityModules.size();
    stats["entityScripts"] = _entityHosts.size();
    if (_main && _main->host) {
        const auto& host = _main->host->statistics();
        stats["calls"] = qulonglong(host.calls);
        stats["gets"] = qulonglong(host.gets);
        stats["sets"] = qulonglong(host.sets);
        stats["signalsDelivered"] = qulonglong(host.signalsDelivered);
        stats["callbacksDelivered"] = qulonglong(host.callbacksDelivered);
        stats["bytesToGuest"] = qulonglong(host.bytesToGuest);
        stats["bytesFromGuest"] = qulonglong(host.bytesFromGuest);
    }
    if (_main && _main->instance) {
        stats["memoryBytes"] = qulonglong(_main->instance->memorySize());
    }
    return stats;
}

// --- the globals the QtScript engine gives as a native constructor or a plain object ------------------------------

AudioEffectOptionsFactory::AudioEffectOptionsFactory(QObject* parent) : QObject(parent) {
    // Audio.setReverbOptions takes a const AudioEffectOptions*: the host interface finds it by this name
    qRegisterMetaType<AudioEffectOptions*>();
}

QObject* AudioEffectOptionsFactory::create(const QVariantMap& properties) {
    auto isNumber = [](const QVariant& value) {
        switch (value.userType()) {
            case QMetaType::Int:
            case QMetaType::UInt:
            case QMetaType::LongLong:
            case QMetaType::ULongLong:
            case QMetaType::Float:
            case QMetaType::Double:
                return true;
            default:
                return false;
        }
    };
    // as the QtScript constructor reads its argument: the defaults, then each known option that is a number
    auto options = new AudioEffectOptions();
    options->setParent(this);
    const QMetaObject* meta = options->metaObject();
    for (auto it = properties.constBegin(); it != properties.constEnd(); ++it) {
        const QByteArray name = it.key().toUtf8();
        if (meta->indexOfProperty(name.constData()) >= 0 && isNumber(it.value())) {
            options->setProperty(name.constData(), it.value());
        }
    }
    return options;
}

QVariantMap ResourceStates::getState() const {
    // the keys and values of ScriptableResource::State, as the QtScript engine's Resource.State has them
    QVariantMap states;
    const QMetaEnum metaEnum = QMetaEnum::fromType<ScriptableResource::State>();
    for (int i = 0; i < metaEnum.keyCount(); ++i) {
        states[QString::fromUtf8(metaEnum.key(i))] = metaEnum.value(i);
    }
    return states;
}
