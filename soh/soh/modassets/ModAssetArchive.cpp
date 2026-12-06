#include "ModAssetArchive.h"
#include "soh/Enhancements/AssetPackDiscovery.h"
#include "ship/resource/ResourceManager.h"
#include "ship/resource/archive/O2rArchive.h"
#include "shiplua/host/ModHost.h"
#include "spdlog/spdlog.h"
#include <stdexcept>
#include <utility>

namespace SohModAssets {
ModAssetArchive::ModAssetArchive(const std::string& path, std::string prefix, Hashes aliasesOrReserved,
                                 bool explicitAliases, std::shared_ptr<Ship::Archive> backend)
    : Ship::Archive(path), mInner(backend ? std::move(backend) : std::make_shared<Ship::O2rArchive>(path)),
      mPrefix(std::move(prefix)), mAliasInput(std::move(aliasesOrReserved)), mExplicitAliases(explicitAliases) {
}

bool ModAssetArchive::IsRenderPath(const std::string& path) {
    return path.rfind("objects/", 0) == 0 || path.rfind("textures/", 0) == 0;
}

bool ModAssetArchive::Open() {
    if (mOpened)
        throw std::logic_error("ModAssetArchive: reabertura de wrapper imutavel");
    mOpened = true;
    if (!mInner->Open())
        return false;
    mOriginals = *mInner->ListFiles();
    for (const auto& [hash, path] : mOriginals) {
        IndexFile(mPrefix + path);
        if (IsRenderPath(path) && (mExplicitAliases ? mAliasInput.contains(hash) : !mAliasInput.contains(hash))) {
            IndexFile(path);
            mAliases.insert(hash);
        }
    }
    if (mExplicitAliases && mAliases != mAliasInput)
        return false;
    Hashes().swap(mAliasInput); // A reserva do VFS inicial só é necessária durante a preparação.
    SPDLOG_INFO("ShipLua exp\xC3\xB4s {} assets sob '{}' ({} com alias direto, {} sem alias)", mOriginals.size(),
                mPrefix, mAliases.size(), mOriginals.size() - mAliases.size());
    return !mOriginals.empty();
}

bool ModAssetArchive::Close() {
    return mInner->Close();
}

std::shared_ptr<Ship::File> ModAssetArchive::LoadFile(const std::string& path) {
    if (!HasFile(path))
        return nullptr;
    return mInner->LoadFile(path.rfind(mPrefix, 0) == 0 ? path.substr(mPrefix.size()) : path);
}

std::shared_ptr<Ship::File> ModAssetArchive::LoadFile(uint64_t hash) {
    const auto files = ListFiles();
    const auto found = files->find(hash);
    return found == files->end() ? nullptr : LoadFile(found->second);
}

bool ModAssetArchive::WriteFile(const std::string&, const std::vector<uint8_t>&) {
    return false;
}
const Names& ModAssetArchive::OriginalFiles() const {
    return mOriginals;
}
const Hashes& ModAssetArchive::Aliases() const {
    return mAliases;
}
const std::string& ModAssetArchive::Prefix() const {
    return mPrefix;
}

std::shared_ptr<Ship::Archive> MountModAssetArchive(Ship::ArchiveManager& manager, const std::filesystem::path& path,
                                                    const std::string& prefix, bool allowRenderAliases) {
    Hashes reserved;
    if (allowRenderAliases) {
        const auto mounted = manager.GetArchives();
        for (const auto& archive : *mounted) {
            for (const auto& [hash, name] : *archive->ListFiles())
                reserved.insert(hash);
        }
    }
    auto archive = std::make_shared<ModAssetArchive>(path.string(), prefix, std::move(reserved), !allowRenderAliases);
    archive->Load();
    return archive->IsLoaded() ? manager.AddArchive(archive) : nullptr;
}

bool RemoveMountedArchive(Ship::ResourceManager& manager, Ship::ArchiveManager& archives,
                          const std::shared_ptr<Ship::Archive>& archive) {
    const auto files = *archive->ListFiles();
    if (archives.RemoveArchive(archive) != 1)
        return false;
    for (const auto& [hash, path] : files)
        manager.UnloadResource(path);
    return true;
}

std::size_t MountLoadedPackageAssets(Ship::ArchiveManager& manager, const std::filesystem::path& cacheRoot,
                                     const ShipLua::ModLoadReport& report, Archives& privateArchives) {
    const auto previousCount = privateArchives.size();
    for (const auto& entry :
         SohAssetPacks::DiscoverLoadedPackageArchives(cacheRoot, report.loadedIds, report.loadedDirectories)) {
        const std::string prefix = "mod/" + entry.archivePath.stem().string() + "/";
        if (auto mounted = MountModAssetArchive(manager, entry.archivePath, prefix, false)) {
            SPDLOG_INFO("ShipLua montou assets privados de '{}' sob '{}'", entry.modId, prefix);
            privateArchives.push_back(std::move(mounted));
        } else {
            SPDLOG_WARN("ShipLua nao conseguiu montar '{}'", entry.archivePath.string());
        }
    }
    return privateArchives.size() - previousCount;
}

void UnloadMods(Ship::ResourceManager* manager, Archives& privateArchives, std::unique_ptr<ShipLua::ModHost>& modHost) {
    const auto archives = manager ? manager->GetArchiveManager() : nullptr;
    if (archives) {
        for (auto it = privateArchives.rbegin(); it != privateArchives.rend(); ++it)
            RemoveMountedArchive(*manager, *archives, *it);
    }
    // Solta os archives do host antes que ModHost feche os providers e limpe os pacotes extraídos no Windows.
    privateArchives.clear();
    modHost.reset();
}
} // namespace SohModAssets
