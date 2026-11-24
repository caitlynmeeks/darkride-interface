import re
import hashlib
import subprocess
import sys
import time
import os
import json
import argparse
import faulthandler
import concurrent
import platform
from os.path import expanduser
from concurrent.futures import ThreadPoolExecutor
from argparse import ArgumentParser
from pathlib import Path
from threading import Lock

    # # Target dependant Custom rule on the SHADER_FILE
    # if (ANDROID)
    #     set(GLPROFILE LINUX_GL)
    # else() 
    #     if (APPLE)
    #         set(GLPROFILE MAC_GL)
    #     elseif(UNIX)
    #         set(GLPROFILE LINUX_GL)
    #     else()
    #         set(GLPROFILE PC_GL)
    #     endif()
    # endif()

def getTypeForScribeFile(scribefilename):
    last = scribefilename.rfind('.')
    extension = scribefilename[last:]
    switcher = {
        '.slv': 'vert',
        '.slf': 'frag',
        '.slg': 'geom',
        '.slc': 'comp',
    }
    if not extension in switcher:
        raise ValueError("Unknown scribe file type for " + scribefilename)
    return switcher.get(extension)

def getCommonScribeArgs(scribefile, includeLibs):
    scribeArgs = [os.path.join(args.tools_dir, 'scribe')]
    # FIXME use the sys.platform to set the correct value
    scribeArgs.extend(['-D', 'GLPROFILE', 'PC_GL'])
    scribeArgs.extend(['-T', getTypeForScribeFile(scribefile)])
    for lib in includeLibs:
        scribeArgs.extend(['-I', args.source_dir + '/libraries/' + lib + '/src/' + lib + '/'])
        scribeArgs.extend(['-I', args.source_dir + '/libraries/' + lib + '/src/'])
    scribeArgs.append(scribefile)
    return scribeArgs

extensionsHeaderMutex = Lock()

def getExtensionsHeader(dialect, variant, extensions):
    extensionHeader = '{}/extensions_{}_{}.glsl'.format(args.build_dir, dialect, variant)
    with extensionsHeaderMutex:
        if not os.path.exists(extensionHeader):
            extensionsDefines = []
            for extension in extensions:
                extensionsDefines.append('#define HAVE_{}'.format(extension))
            # make sure we end with a line feed
            extensionsDefines.append("\r\n")
            with open(extensionHeader, "w") as f:
                f.write('\r\n'.join(extensionsDefines))
    return extensionHeader

def getDialectAndVariantHeaders(dialect, variant, extensions=None):
    result = []
    headerPath = args.source_dir + '/libraries/shaders/headers/'
    versionHeader = headerPath + dialect + '/version.glsl'
    result.append(versionHeader)
    if extensions is not None:
        result.append(getExtensionsHeader(dialect, variant, extensions))
    dialectHeader = headerPath + dialect + '/header.glsl'
    result.append(dialectHeader)
    variantHeader = headerPath + ('stereo.glsl' if (variant == 'stereo') else 'mono.glsl')
    result.append(variantHeader)
    return result

def getDefines(defines):
    definesList = []
    if defines:
        definesSplit = defines.split("_")
        for define in definesSplit:
            definesList.append('HIFI_USE_{} 1'.format(define.upper()))
    return definesList

class ScribeDependenciesCache:
    cache = {}
    lock = Lock()
    filename = ''

    def __init__(self, filename):
        self.filename = filename

    def load(self):
        jsonstr = '{}'
        if (os.path.exists(self.filename)):
            with open(self.filename) as f:
                jsonstr = f.read()
        self.cache = json.loads(jsonstr)

    def save(self):
        with open(self.filename, "w") as f:
            f.write(json.dumps(self.cache))

    def get(self, scribefile, dialect, variant, defines):
        key = self.key(scribefile, dialect, variant, defines)
        with self.lock:
            if key in self.cache:
                return self.cache[key].copy()
        return None

    def key(self, scribeFile, dialect, variant, defines):
        return ':'.join([scribeFile, dialect, variant, defines])

    def getOrGen(self, scribefile, includeLibs, dialect, variant, defines):
        result = self.get(scribefile, dialect, variant, defines)
        if result is None:
            result = self.gen(scribefile, includeLibs, dialect, variant, defines)
        return result

    def gen(self, scribefile, includeLibs, dialect, variant, defines):
        scribeArgs = getCommonScribeArgs(scribefile, includeLibs)
        scribeArgs.extend(['-M'])
        processResult = subprocess.run(scribeArgs, stdout=subprocess.PIPE, stdin=subprocess.DEVNULL, timeout=TOOL_TIMEOUT)
        if (0 != processResult.returncode):
            raise RuntimeError("Unable to parse scribe dependencies for file {} with defines: {}".format(scribefile, defines))
        result = processResult.stdout.decode("utf-8").splitlines(False)
        result.append(scribefile)
        result.extend(getDialectAndVariantHeaders(dialect, variant))
        result.extend(getDefines(defines))
        key = self.key(scribefile, dialect, variant, defines)
        with self.lock:
            self.cache[key] = result.copy()
        return result

def getFileTimes(files):
    if isinstance(files, str):
        files = [files]
    return list(map(lambda f: os.path.getmtime(f) if os.path.isfile(f) else -1, files))

def outOfDate(inputs, output):
    oldestInput = max(getFileTimes(inputs))
    youngestOutput = min(getFileTimes(output))
    diff = youngestOutput - oldestInput
    return oldestInput >= youngestOutput

# A tool that hangs fails the build after this long, naming the command, instead of stalling it
TOOL_TIMEOUT = 600

def executeSubprocess(processArgs):
    processResult = subprocess.run(processArgs, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   stdin=subprocess.DEVNULL, timeout=TOOL_TIMEOUT)
    if (0 != processResult.returncode):
        raise RuntimeError('Call to "{}" failed.\n\narguments:\n{}\n\nstdout:\n{}\n\nstderr:\n{}'.format(
            processArgs[0],
            ' '.join(processArgs[1:]), 
            processResult.stdout.decode('utf-8'),
            processResult.stderr.decode('utf-8')))

folderMutex = Lock()

# A shader material's text compiled when the app is built (a command's optional 'block:<file>:<version>' field): the
# two replacements the app makes at run time for a material's downloaded text (shader::Source::doReplacement,
# Procedural.cpp), made here in scribe's output before it is compiled, so the stored module is of exactly the text the
# app would hand an OpenGL driver. Bytes in, bytes out: no newline or encoding change.
BLOCK_BEGIN = b'//PROCEDURAL_BLOCK_BEGIN'
BLOCK_END = b'//PROCEDURAL_BLOCK_END'
VERSION_KEY = b'//PROCEDURAL_VERSION'

def parseBlockField(field):
    # 'block:<file>:<version>': the file relative to the source folder (or absolute; a Windows drive's colon is why
    # the version is split off from the right)
    blockFile, _, version = field[len("block:"):].rpartition(':')
    if not blockFile or version not in ('1', '2', '3', '4'):
        raise ValueError('bad block field "{}": block:<file>:<version 1-4>'.format(field))
    return os.path.join(args.source_dir, blockFile), version

def applyBlock(scribedFile, blockFile, version):
    with open(scribedFile, 'rb') as f:
        source = f.read()
    with open(blockFile, 'rb') as f:
        text = f.read()
    # the app applies its two replacements in no fixed order: a text that held a marker could come out two ways
    for marker in (b'//PROCEDURAL_BLOCK', VERSION_KEY):
        if marker in text:
            raise RuntimeError('{} holds the template marker {}'.format(blockFile, marker.decode()))
    for marker in (BLOCK_BEGIN, BLOCK_END, VERSION_KEY):
        if source.count(marker) != 1:
            raise RuntimeError('{}: the template has {} of the marker {}, 1 wanted'.format(
                scribedFile, source.count(marker), marker.decode()))
    begin = source.find(BLOCK_BEGIN)
    end = source.find(BLOCK_END, begin)
    if end == -1:
        raise RuntimeError('{}: the block ends before it begins'.format(scribedFile))
    # from the begin marker up to the end marker, which stays (as the app does)
    source = source[:begin] + text + source[end:]
    source = source.replace(VERSION_KEY, b'#define PROCEDURAL_V' + version.encode(), 1)
    with open(scribedFile, 'wb') as f:
        f.write(source)

def processCommand(line):
    global args
    global scribeDepCache
    glslangExec = args.tools_dir + '/glslangValidator'
    spirvCrossExec = args.tools_dir + '/spirv-cross'
    spirvOptExec = args.tools_dir + '/spirv-tools/spirv-opt'
    if platform.system() == "Windows": # uses an older vcpkg port
        spirvOptExec = args.tools_dir + '/spirv-opt'
    if args.spirv_opt:
        # the pinned SPIRV-Tools built for this machine (cmake/externals/spirv-tools-host): one version everywhere
        spirvOptExec = args.spirv_opt
    if args.spirv_cross:
        # the pinned SPIRV-Cross built for this machine, the same way (Windows' vcpkg port was an older one)
        spirvCrossExec = args.spirv_cross
    params = line.split(';')
    dialect = params.pop(0)
    variant = params.pop(0)
    # relative to the source folder, or absolute when the build folder is on another drive (CMake's relative
    # path between drives is the absolute one), which os.path.join keeps as it is
    scribeFile  = os.path.join(args.source_dir, params.pop(0))
    unoptGlslFile = os.path.join(args.source_dir, params.pop(0))
    defines = ""
    if len(params) > 1 and params[0].startswith("defines:"):
        defines = params.pop(0)
        defines = defines[len("defines:"):]
    blockFile = None
    if len(params) > 1 and params[0].startswith("block:"):
        blockFile, blockVersion = parseBlockField(params.pop(0))
    libs = params

    upoptSpirvFile = unoptGlslFile + '.spv'
    spirvFile = unoptGlslFile + '.opt.spv'
    reflectionFile  = unoptGlslFile + '.json'
    glslFile = unoptGlslFile + '.glsl'
    outputFiles = [unoptGlslFile, spirvFile, reflectionFile, glslFile]

    scribeOutputDir = os.path.abspath(os.path.join(unoptGlslFile, os.pardir))

    # Serialize checking and creation of the output directory to avoid occasional 
    # crashes
    with folderMutex:
        os.makedirs(scribeOutputDir, exist_ok=True)

    scribeDeps = scribeDepCache.getOrGen(scribeFile, libs, dialect, variant, defines)
    if blockFile:
        # a new list: the cache's own is shared with the template's plain command
        scribeDeps = scribeDeps + [blockFile]

    # if the scribe sources (slv, slf, slh, etc), or the dialect/ variant headers are out of date
    # regenerate the scribe GLSL output
    if args.force or outOfDate(scribeDeps, outputFiles):
        print('Processing file {} dialect {} variant {} defines {}'.format(scribeFile, dialect, variant, defines), flush=True)
        if args.dry_run:
            return True

        scribeDepCache.gen(scribeFile, libs, dialect, variant, defines)
        scribeArgs = getCommonScribeArgs(scribeFile, libs)
        for header in getDialectAndVariantHeaders(dialect, variant, args.extensions):
            scribeArgs.extend(['-H', header])
        for define in getDefines(defines):
            defineArgs = ['-D']
            defineArgs.extend(define.split(' '))
            scribeArgs.extend(defineArgs)
        scribeArgs.extend(['-o', unoptGlslFile])
        executeSubprocess(scribeArgs)
        if blockFile:
            applyBlock(unoptGlslFile, blockFile, blockVersion)

        # Generate the un-optimized output
        executeSubprocess([glslangExec, '-V110', '-o', upoptSpirvFile, unoptGlslFile])

        # Optimize the SPIRV. With the target environment named, the optimizer keeps to the module's SPIR-V version
        # (glslang -V110 writes Vulkan 1.0 modules); left to its default, a current spirv-opt may use later forms.
        optArgs = [spirvOptExec]
        if args.spirv_target:
            optArgs.append('--target-env=' + args.spirv_target)
        optArgs.extend(['-O', '-o', spirvFile, upoptSpirvFile])
        executeSubprocess(optArgs)

        # Generation JSON reflection
        executeSubprocess([spirvCrossExec, '--reflect', 'json', '--output', reflectionFile, spirvFile])

        # Generate the optimized GLSL output
        spirvCrossDialect = dialect
        # 310es causes spirv-cross to inject "#extension GL_OES_texture_buffer : require" into the output
        if (dialect == '310es'): spirvCrossDialect = '320es'
        spirvCrossArgs = [spirvCrossExec, '--output', glslFile, spirvFile, '--version', spirvCrossDialect]
        if (dialect == '410'): spirvCrossArgs.append('--no-420pack-extension')
        executeSubprocess(spirvCrossArgs)
        # spirv-cross writes 'unsupported_<opcode>' into the text for an instruction it cannot express in this
        # dialect; the SPIR-V validator cannot see that, and the text then fails only in a driver at run time
        # (Windows OpenGL, 51 programs, 2026-11-18). The build stops here instead, naming the shader. The outputs go
        # first, so the next build makes them again and stops again instead of keeping them as up to date; the text
        # is kept beside them as <shader>.glsl.unsupported (no rule reads it) to show which instruction it was.
        keptText = glslFile + '.unsupported'
        with open(glslFile, 'r', errors='replace') as generated:
            unsupported = 'unsupported_' in generated.read()
        if unsupported:
            os.replace(glslFile, keptText)
            for output in outputFiles + [upoptSpirvFile]:
                if os.path.exists(output):
                    os.remove(output)
            raise RuntimeError('spirv-cross could not express an instruction ("unsupported_" in its {} text): {}'.format(
                dialect, keptText))
        if os.path.exists(keptText):
            os.remove(keptText)
    else:
        # This logic is necessary because cmake will agressively keep re-executing the shadergen 
        # code otherwise
        Path(unoptGlslFile).touch()
        Path(upoptSpirvFile).touch()
        Path(spirvFile).touch()
        Path(glslFile).touch()
        Path(reflectionFile).touch()
    return True



def commandOutputs(line):
    # the files one command writes, as processCommand names them: dialect, the scribe output, its .spv, .opt.spv,
    # .json and .glsl
    params = line.split(';')
    unoptGlslFile = os.path.join(args.source_dir, params[3])
    return params[0], unoptGlslFile, [unoptGlslFile, unoptGlslFile + '.spv', unoptGlslFile + '.opt.spv',
                                      unoptGlslFile + '.json', unoptGlslFile + '.glsl']

def toolVersion(executable):
    if not executable or not os.path.exists(executable):
        return 'missing: {}'.format(executable)
    result = subprocess.run([executable, '--version'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL, timeout=TOOL_TIMEOUT)
    lines = result.stdout.decode('utf-8', 'replace').strip().splitlines()
    return lines[0] if lines else 'no version'

def optimizerExec():
    if args.spirv_opt:
        return args.spirv_opt
    if platform.system() == "Windows":
        return args.tools_dir + '/spirv-opt'
    return args.tools_dir + '/spirv-tools/spirv-opt'

def crossCompilerVersion():
    # the pinned SPIRV-Cross's tag and commit when given; the 2020 tool has no --version, so else its path
    if args.spirv_cross:
        return args.spirv_cross_version or args.spirv_cross
    return args.tools_dir + '/spirv-cross'

def optimizerVersion():
    # The pinned tools' tag and commit when given: a source build's --version line carries its build time, which
    # differs on every machine and every rebuild
    return args.tools_version or toolVersion(optimizerExec())

def toolsStamp():
    # What the outputs depend on besides the scribe sources: the optimizer, its version and its flags. When it differs
    # from the stamp of the last run every shader is made again; a source-only check would keep the old modules.
    return json.dumps({
        'spirv-opt': optimizerVersion(),
        'spirv-cross': crossCompilerVersion(),
        'target-env': args.spirv_target or '',
        'flags': '-O',
    }, sort_keys=True)

def validateStoredModules(commands):
    # Every stored module (the .opt.spv the app's resources carry) through spirv-val for the same target environment.
    # 'report' prints the failures; 'fail' prints them and fails the build.
    failures = []
    lock = Lock()
    def check(line):
        dialect, unoptGlslFile, _ = commandOutputs(line)
        module = unoptGlslFile + '.opt.spv'
        valArgs = [args.spirv_val]
        if args.spirv_target:
            valArgs.extend(['--target-env', args.spirv_target])
        valArgs.append(module)
        result = subprocess.run(valArgs, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                timeout=TOOL_TIMEOUT)
        if result.returncode != 0:
            message = result.stdout.decode('utf-8', 'replace').strip().splitlines()
            with lock:
                failures.append((dialect, os.path.relpath(module, args.build_dir), message[0] if message else ''))
    workers = max(1, os.cpu_count() - 2)
    with ThreadPoolExecutor(max_workers=workers) as executor:
        list(executor.map(check, commands))
    perDialect = {}
    for dialect, _, _ in failures:
        perDialect[dialect] = perDialect.get(dialect, 0) + 1
    print('spirv-val ({}, {}): {} of {} stored modules invalid{}'.format(
        args.tools_version or toolVersion(args.spirv_val), args.spirv_target or 'default target', len(failures), len(commands),
        ''.join(' [{}: {}]'.format(d, n) for d, n in sorted(perDialect.items()))), flush=True)
    for dialect, module, message in sorted(failures):
        print('  invalid: {} : {}'.format(module, message), flush=True)
    if failures and args.spirv_val_mode == 'fail':
        raise RuntimeError('{} stored shader modules are not valid SPIR-V for {}'.format(len(failures), args.spirv_target))

def outputsHash(commands):
    # One hash over the generated modules, reflection and GLSL (sorted by path relative to the build folder, then
    # bytes), so two machines can show they make the same shaders; written beside the outputs and printed. Scribe's own
    # text output is left out: it carries the time it was generated. The text outputs (.json, .glsl) are hashed with
    # CR LF read as LF, as Windows writes them with CR LF: one number on every platform. The SPIR-V modules are hashed
    # as they are. One more line per dialect, the same hash over that dialect's files alone: a Mac build makes one
    # dialect and Windows two, so a dialect's line is the one to compare between them.
    dialectOf = {}
    for line in commands:
        dialect, _, outputs = commandOutputs(line)
        for f in outputs[1:]:
            dialectOf[f] = dialect
    # sorted on the relative path with '/', as hashed (Windows' backslash sorts after digits and capitals, '/' before
    # them, so a native-path sort could order 'gpu/' and 'gpu2' differently on the two platforms)
    files = sorted(dialectOf, key=lambda f: os.path.relpath(f, args.build_dir).replace(os.sep, '/'))
    digest = hashlib.sha256()
    perDialect = {}
    for f in files:
        with open(f, 'rb') as data:
            content = data.read()
        if f.endswith(('.json', '.glsl')):
            content = content.replace(b'\r\n', b'\n')
        chunk = os.path.relpath(f, args.build_dir).replace(os.sep, '/').encode('utf-8') + b'\0' + content + b'\0'
        digest.update(chunk)
        entry = perDialect.setdefault(dialectOf[f], [0, hashlib.sha256()])
        entry[0] += 1
        entry[1].update(chunk)
    lines = ['shader outputs: {} files, sha256 {} (optimizer: {}; cross-compiler: {}; target: {})'.format(
        len(files), digest.hexdigest(), optimizerVersion(), crossCompilerVersion(), args.spirv_target or 'default')]
    lines += ['shader outputs {}: {} files, sha256 {}'.format(dialect, count, dialectDigest.hexdigest())
              for dialect, (count, dialectDigest) in sorted(perDialect.items())]
    with open(os.path.join(args.build_dir, 'shaders-sha256.txt'), 'w') as out:
        out.write('\n'.join(lines) + '\n')
    for text in lines:
        print(text, flush=True)

def main():
    commands = args.commands.read().splitlines(False)
    commands = [c for c in commands if c.strip()]
    stampFile = os.path.join(args.build_dir, 'shadergen-tools.json')
    stamp = toolsStamp()
    oldStamp = Path(stampFile).read_text() if os.path.exists(stampFile) else ''
    if stamp != oldStamp and not args.force:
        print('Shader tools changed since the last run: every shader is made again ({})'.format(stamp), flush=True)
        args.force = True
    if args.debug:
        for command in commands:
            processCommand(command)
    else:
        workers = max(1, os.cpu_count() - 2)
        with ThreadPoolExecutor(max_workers=workers) as executor:
            for result in executor.map(processCommand, commands):
                if not result:
                    raise RuntimeError("Failed to execute all subprocesses")
            executor.shutdown()
    if args.dry_run:
        return
    Path(stampFile).write_text(stamp)
    if args.spirv_val:
        validateStoredModules(commands)
    outputsHash(commands)


parser = ArgumentParser(description='Generate shader artifacts.')
parser.add_argument('--extensions', type=str, nargs='*', help='Available extensions for the shaders')
parser.add_argument('--commands', type=argparse.FileType('r'), help='list of commands to execute')
parser.add_argument('--tools-dir', type=str, help='location of the host compatible binaries')
parser.add_argument('--build-dir', type=str, help='The build directory base path')
parser.add_argument('--source-dir', type=str, help='The root directory of the git repository')
parser.add_argument('--debug', action='store_true')
parser.add_argument('--force', action='store_true', help='Ignore timestamps and force regeneration of all files')
parser.add_argument('--dry-run', action='store_true', help='Report the files that would be process, but do not output')
parser.add_argument('--spirv-opt', type=str, default='', help='The optimizer to run instead of the tools folder\'s (the pinned host build)')
parser.add_argument('--spirv-val', type=str, default='', help='A validator to run over every stored module after the build')
parser.add_argument('--spirv-target', type=str, default='', help='The target environment for the optimizer and the validator (e.g. vulkan1.0)')
parser.add_argument('--spirv-val-mode', type=str, default='fail', choices=['report', 'fail'], help='Invalid modules: report them, or fail the build')
parser.add_argument('--tools-version', type=str, default='', help='The pinned tools\' version, printed and part of the tools stamp')
parser.add_argument('--spirv-cross', type=str, default='', help='The cross-compiler to run instead of the tools folder\'s (the pinned host build)')
parser.add_argument('--spirv-cross-version', type=str, default='', help='The pinned cross-compiler\'s version, printed and part of the tools stamp')

# Windows: a tool that can't load a DLL fails with an error code instead of opening a dialog that nobody
# answers on a build machine (the children inherit this)
if platform.system() == "Windows":
    import ctypes
    SEM_FAILCRITICALERRORS = 0x0001
    SEM_NOGPFAULTERRORBOX = 0x0002
    SEM_NOOPENFILEERRORBOX = 0x8000
    ctypes.windll.kernel32.SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)

# SHADERGEN_STACK_DUMP=<seconds>: print every thread's stack that often, to show where a stalled run is stuck
faulthandler.enable()
if os.environ.get('SHADERGEN_STACK_DUMP'):
    faulthandler.dump_traceback_later(int(os.environ['SHADERGEN_STACK_DUMP']), repeat=True)

args = None
if len(sys.argv) == 1:
    # for debugging
    sourceDir = expanduser('~/git/hifi')
    toolsDir = 'd:/hifi/vcpkg/android/fd82f0a8/installed/x64-windows/tools'
    buildPath = sourceDir + '/build_android'
    commandsPath = buildPath + '/libraries/shaders/shadergen.txt'
    shaderDir = buildPath + '/libraries/shaders'
    testArgs = '--commands {} --tools-dir {} --build-dir {} --source-dir {}'.format(
        commandsPath, toolsDir, shaderDir, sourceDir
    ).split()
    testArgs.append('--debug')
    testArgs.append('--force')
    testArgs.extend('--extensions EXT_clip_cull_distance'.split())
    #testArgs.append('--dry-run')
    args = parser.parse_args(testArgs)
else:
    args = parser.parse_args()

scribeDepCache = ScribeDependenciesCache(args.build_dir + '/shaderDeps.json')
scribeDepCache.load()
main()
scribeDepCache.save()

