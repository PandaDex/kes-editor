#include "assets/AssetTypeMap.h"

const QMap<QString, QString> kAssetEditors = {

    { "rml", "code {root} {file}|notepad" },
    { "rcss", "code {root} {file}|notepad" },
    { "slang", "code {root} {file}|notepad" },
    { "shader", "code {root} {file}|notepad" },
    { "dec", "code {root} {file}|notepad" },
    { "kproject", "code {root} {file}|notepad" },
    { "ini", "code {root} {file}|notepad" },
    { "txt", "code {root} {file}|notepad" },

    { "png", "@system" },
    { "jpg", "@system" },
    { "jpeg", "@system" },
    { "bmp", "@system" },
    { "tif", "@system" },
    { "tiff", "@system" },
    { "hdr", "@system" },
    { "wav", "@system" },
    { "mp3", "@system" },
    { "ogg", "@system" },
    { "gltf", "@system" },
    { "glb", "@system" },
    { "fbx", "@system" },
    { "obj", "@system" },

};

const QStringList kToolSearchDirs = {
    ".",
    "tools",
    "../out/build/dev/tools/modelImporter/Debug",
    "../out/build/dev/tools/modelImporter/Release",
    "../out/build/dev/tools/modelImporter/RelWithDebInfo",
};

const QString kImporterProgram = "model-importer";

const QList<ImportRule> kImportRules = {
    { "Models and animations", { "fbx", "gltf", "glb", "obj" }, "kmodel", "meshes" },
    { "Textures", { "png", "jpg", "jpeg", "bmp", "tif", "tiff" }, "ktex", "textures" },
    { "HDR environments", { "hdr" }, "kenv", "textures/environments" },
    { "Sounds", { "wav", "mp3", "ogg" }, "snd", "sounds" },
};
