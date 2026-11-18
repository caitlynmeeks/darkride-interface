//
//  ResourceSizeLimit.h
//  libraries/networking/src
//
//  Created by servers on 2026-11-02.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_ResourceSizeLimit_h
#define hifi_ResourceSizeLimit_h

#include <QtCore/QString>
#include <QtCore/QStringList>

// The most a download from a web server may be, by the kind of file its address names: past it the download stops
// and the request fails, and the same number caps what a gzip or brotli download may unpack to. The numbers leave
// room above the largest real files in Darkride's worlds (measured 2026-11-02: models 22 MB, textures 18 MB, sounds
// 19 MB, scripts 30 KB) for avatars and imported worlds, and stay well under what the app can hold in memory.
namespace ResourceSizeLimit {

static const int MIB = 1024 * 1024;
static const int MODEL = 128 * MIB;     // fbx, glb, gltf, obj
static const int TEXTURE = 64 * MIB;    // png, jpg, ktx, webp, hdr and the like
static const int SOUND = 96 * MIB;      // wav, mp3, ogg, flac: a few minutes of uncompressed music
static const int SCRIPT = 16 * MIB;     // js, mjs, and wasm: a script that is a WebAssembly module (about 100 KB)
static const int COLLISION = 8 * MIB;   // a model's collision file (hfm/CollisionFile.h: the same number as its MAX_BYTES)
static const int TERRAIN = 32 * MIB;   // drkt: a terrain's voxel file, which a physics server holds whole (the largest real one is ~10 MB)
static const int OTHER = 128 * MIB;     // world files, JSON, and anything whose ending names no kind
// What a script downloads itself (Assets.getAsset, Assets.downloadData), whatever its ending, and what it unpacks: the
// file is copied into the script's memory, where it costs several times its size (measured 2026-11-12: a 16 MB file
// about 140 MB; a 100 MB one could not be handed over at all)
static const int SCRIPT_DOWNLOAD = 16 * MIB;

// A kind of file: the most one may be, and its name for a message ("over the 16 MB limit for scripts")
struct Kind {
    int limit;
    const char* name;
};

// path: the address's path, without its query; its ending (case ignored) decides
inline Kind kindForPath(const QString& path) {
    const int slash = path.lastIndexOf('/');
    const int dot = path.lastIndexOf('.');
    if (dot < 0 || dot < slash) {
        return { OTHER, "other files" };
    }
    const QString ending = path.mid(dot + 1).toLower();
    static const QStringList models { "fbx", "glb", "gltf", "obj" };
    static const QStringList textures { "png", "jpg", "jpeg", "jfif", "ktx", "ktx2", "webp", "hdr", "exr", "bmp", "tga", "gif" };
    static const QStringList sounds { "wav", "mp3", "ogg", "flac", "raw", "opus" };
    static const QStringList scripts { "js", "mjs", "wasm" };
    if (models.contains(ending)) {
        return { MODEL, "models" };
    }
    if (textures.contains(ending)) {
        return { TEXTURE, "textures" };
    }
    if (sounds.contains(ending)) {
        return { SOUND, "sounds" };
    }
    if (scripts.contains(ending)) {
        return { SCRIPT, "scripts" };
    }
    if (ending == "collision") {
        return { COLLISION, "collision files" };
    }
    if (ending == "drkt") {
        return { TERRAIN, "terrain files" };
    }
    return { OTHER, "other files" };
}

inline int forPath(const QString& path) {
    return kindForPath(path).limit;
}
}

#endif // hifi_ResourceSizeLimit_h
