#include "asset_import.h"
#include <exception>
#include <filesystem>
#include "environment_import_api.h"
#include "sound_import_api.h"

AssetImportKind DetectAssetImportKind(const std::string& path)
{
    if (CanImportModelSource(path))
        return AssetImportKind::Model;
    if (CanImportTextureSource(path))
        return AssetImportKind::Texture;
    if (CanImportEnvironmentSource(path))
        return AssetImportKind::Environment;
    if (CanImportSoundSource(path))
        return AssetImportKind::Sound;
    return AssetImportKind::None;
}

const char* AssetImportExtension(AssetImportKind kind)
{
    switch (kind)
    {
    case AssetImportKind::Model:       return ".kmodel";
    case AssetImportKind::Texture:     return ".ktex";
    case AssetImportKind::Environment: return ".kenv";
    case AssetImportKind::Sound:       return ".snd";
    default:                           return "";
    }
}

AssetImportResult ImportAsset(AssetImportRequest request)
{
    AssetImportResult result;
    const AssetImportKind kind = DetectAssetImportKind(request.input);
    if (kind == AssetImportKind::None)
    {
        result.error = "unsupported source format";
        return result;
    }

    std::filesystem::path output = request.output.empty()
        ? std::filesystem::path(request.input).replace_extension(AssetImportExtension(kind))
        : std::filesystem::path(request.output);
    if (!output.has_extension())
        output.replace_extension(AssetImportExtension(kind));
    result.output = output.string();

    request.model.warnings = &result.warnings;
    try
    {
        switch (kind)
        {
        case AssetImportKind::Model:
            result.ok = ImportModelToKModel(request.input, result.output, result.error, request.model);
            break;
        case AssetImportKind::Texture:
            result.ok = ImportTextureToKTex(request.input, result.output, result.error, request.texture);
            break;
        case AssetImportKind::Environment:
            result.ok = ImportEnvironmentToKEnv(request.input, result.output, result.error, request.environment);
            break;
        case AssetImportKind::Sound:
            result.ok = ImportSoundToSnd(request.input, result.output, result.error, !request.soundPcm);
            break;
        default:
            break;
        }
    }
    catch (const std::exception& e)
    {
        // A crash used to take down only the importer process; keep the editor alive for what we can catch.
        result.ok = false;
        result.error = e.what();
    }
    if (!result.ok && result.error.empty())
        result.error = "import failed";
    return result;
}
