#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace SohAssetPacks {

struct AssetPack {
    std::string stem;
    std::filesystem::path path;
};

struct Discovery {
    std::vector<AssetPack> archives;
    std::vector<std::filesystem::path> ootrsFiles;
    std::vector<std::string> legacyModsFiles;
};

// SDK v1 D1: recebe quantos mods carregados resolveram engine = extended (ShipLua::CountExtendedEngineMods), não
// quantos mods carregaram. Mod com engine = "upstream" mantém o jogo no motor do upstream.
inline bool ShouldEnableExtendedEngine(std::size_t extendedModCount) {
    return extendedModCount != 0;
}

inline std::string ArchiveExtension(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

inline bool IsInternalModDirectory(const std::filesystem::path& path) {
    std::error_code error;
    return path.filename().string().starts_with(".shiplua-") ||
           std::filesystem::is_regular_file(path / "manifest.toml", error);
}

inline Discovery Discover(const std::filesystem::path& resourcepacks, const std::filesystem::path& mods) {
    Discovery result;
    std::set<std::string> packNames;
    auto scan = [&](const std::filesystem::path& root, bool legacy) {
        std::vector<std::filesystem::path> archives;
        std::error_code iterationError;
        constexpr auto options = std::filesystem::directory_options::skip_permission_denied |
                                 std::filesystem::directory_options::follow_directory_symlink;
        for (std::filesystem::recursive_directory_iterator it(root, options, iterationError), end;
             !iterationError && it != end; it.increment(iterationError)) {
            std::error_code entryError;
            if (legacy && it->is_directory(entryError) && IsInternalModDirectory(it->path())) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(entryError))
                continue;

            const auto extension = ArchiveExtension(it->path());
            if (extension == ".ootrs") {
                result.ootrsFiles.push_back(it->path());
            } else if (extension == ".o2r"
#ifdef INCLUDE_MPQ_SUPPORT
                       || extension == ".otr"
#endif
            ) {
                archives.push_back(it->path());
            } else {
                continue;
            }
            if (legacy)
                result.legacyModsFiles.push_back(it->path().lexically_relative(root).generic_string());
        }
        std::sort(archives.begin(), archives.end(), [](const auto& left, const auto& right) {
            return left.generic_string() < right.generic_string();
        });
        for (const auto& path : archives) {
            auto stem = path.stem().generic_string();
            if (packNames.insert(stem).second)
                result.archives.push_back({ std::move(stem), path });
        }
    };

    // The primary folder wins when both folders contain the same pack name.
    scan(resourcepacks, false);
    scan(mods, true);
    std::sort(result.legacyModsFiles.begin(), result.legacyModsFiles.end());
    std::sort(result.ootrsFiles.begin(), result.ootrsFiles.end());
    return result;
}

struct LoadedModArchive {
    std::string modId;
    std::filesystem::path modDirectory;
    std::filesystem::path archivePath;
};

inline std::vector<std::filesystem::path>
DiscoverModDirectoryPrivateArchives(const std::filesystem::path& modDirectory) {
    std::vector<std::filesystem::path> archives;
    std::error_code error;
    for (std::filesystem::directory_iterator asset(modDirectory / "assets", error), end; !error && asset != end;
         asset.increment(error)) {
        std::error_code fileError;
        const auto extension = ArchiveExtension(asset->path());
        if ((extension == ".o2r" || extension == ".otr") && asset->is_regular_file(fileError))
            archives.push_back(asset->path());
    }
    std::sort(archives.begin(), archives.end(), [](const auto& left, const auto& right) {
        return left.generic_string() < right.generic_string();
    });
    return archives;
}

inline std::vector<std::pair<std::filesystem::path, std::filesystem::path>>
DiscoverPrivateArchives(const std::filesystem::path& root) {
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> archives;
    std::error_code error;
    for (std::filesystem::directory_iterator mod(root, error), end; !error && mod != end; mod.increment(error)) {
        std::error_code entryError;
        if (!mod->is_directory(entryError) || mod->path().filename().string().starts_with(".shiplua-") ||
            !IsInternalModDirectory(mod->path()))
            continue;
        for (const auto& archive : DiscoverModDirectoryPrivateArchives(mod->path()))
            archives.emplace_back(archive, mod->path());
    }
    std::sort(archives.begin(), archives.end());
    return archives;
}

// Usa as origens retornadas pelo ModHost, na ordem de carga. Cada pacote extraído é filho direto do cache.
inline std::vector<LoadedModArchive>
DiscoverLoadedPackageArchives(const std::filesystem::path& cacheRoot, const std::vector<std::string>& loadedIds,
                              const std::map<std::string, std::filesystem::path>& loadedDirectories) {
    std::vector<LoadedModArchive> result;
    std::set<std::string> seenArchives;
    for (const std::string& modId : loadedIds) {
        const auto dirIt = loadedDirectories.find(modId);
        if (dirIt == loadedDirectories.end() || dirIt->second.empty())
            continue;
        std::error_code dirError;
        const auto normDir = std::filesystem::absolute(dirIt->second, dirError).lexically_normal();
        if (dirError || !std::filesystem::equivalent(normDir.parent_path(), cacheRoot, dirError))
            continue;
        for (const auto& archive : DiscoverModDirectoryPrivateArchives(normDir)) {
            std::error_code fileError;
            const auto normArchive = std::filesystem::absolute(archive, fileError).lexically_normal();
            const auto& finalArchive = fileError ? archive : normArchive;
            if (seenArchives.insert(finalArchive.generic_string()).second)
                result.push_back({ modId, normDir, finalArchive });
        }
    }
    return result;
}

} // namespace SohAssetPacks
