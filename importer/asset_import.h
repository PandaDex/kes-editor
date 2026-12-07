#pragma once
#include <string>
#include <vector>
#include "environment_bake.h"
#include "model_import_api.h"
#include "texture_import_api.h"

enum class AssetImportKind
{
    None,
    Model,
    Texture,
    Environment,
    Sound
};

struct AssetImportRequest
{
    std::string input;
    std::string output; // empty: next to the input with the imported extension
    ModelImportOptions model;
    TextureImportOptions texture;
    EnvironmentBakeOptions environment;
    bool soundPcm = false; // float PCM instead of QOA
};

struct AssetImportResult
{
    bool ok = false;
    std::string output;
    std::string error;
    std::vector<std::string> warnings;
};

AssetImportKind DetectAssetImportKind(const std::string& path);
const char* AssetImportExtension(AssetImportKind kind); // ".kmodel", ".ktex", ".kenv", ".snd"

// Blocking; safe to run on a worker thread, one import at a time.
AssetImportResult ImportAsset(AssetImportRequest request);
