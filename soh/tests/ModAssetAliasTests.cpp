#include "shiplua/native/ship_native_abi.h"

struct PackageLifecycleService {
    void* user;
    ShipNativeStatus(SHIP_NATIVE_CALL* ready)(void* user, uint64_t* handle);
    void(SHIP_NATIVE_CALL* shutdown)(void* user, uint64_t handle);
};

#if defined(OOT_MOD_ASSET_SHUTDOWN_FIXTURE)
namespace {
struct ProviderState {
    const PackageLifecycleService* service;
    uint64_t handle = 0;
};

ShipNativeStatus SHIP_NATIVE_CALL CheckReady(void* instance, const char*, uint32_t, ShipNativeWriteFn write,
                                             void* writer) {
    auto& state = *static_cast<ProviderState*>(instance);
    const auto status = state.service->ready(state.service->user, &state.handle);
    return status == SHIP_NATIVE_OK ? write(writer, "ready", 5) : status;
}

ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    auto* service = static_cast<const PackageLifecycleService*>(
        runtime->get_service(runtime->context, "test.package_lifecycle", 1, sizeof(PackageLifecycleService)));
    if (!service)
        return SHIP_NATIVE_UNSUPPORTED;
    auto* state = new ProviderState{ service };
    *instance = state;
    return runtime->register_function(runtime->context, "check_ready", CheckReady, state);
}

void SHIP_NATIVE_CALL Shutdown(void* instance) {
    auto* state = static_cast<ProviderState*>(instance);
    if (state && state->handle)
        state->service->shutdown(state->service->user, state->handle);
    delete state;
}
} // namespace

extern "C" SHIP_NATIVE_EXPORT const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query() {
    static const ShipNativeDescriptor descriptor = { sizeof(ShipNativeDescriptor), SHIP_NATIVE_ABI_MAJOR, 0, Init,
                                                     Shutdown };
    return &descriptor;
}
#else
// HOST-SLIM-001 F4: regressão sem jogo; erros continuam ativos em Release (sem assert/NDEBUG).
#include "soh/Enhancements/AssetPackDiscovery.h"
#include "soh/modassets/ModAssetAliasPlan.h"
#include "ship/resource/ResourceManager.h"
#include "ship/resource/ResourceFactory.h"
#include "ship/utils/StrHash64.h"
#include "shiplua/host/ModHost.h"
#include "shiplua/manifest/ManifestParser.h"
#include <atomic>
#include <initializer_list>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <future>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <zip.h>

namespace {
using namespace SohModAssets;
using Files = std::unordered_map<std::string, std::string>;
void Require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
std::string Bytes(const std::shared_ptr<Ship::File>& file) {
    return file && file->Buffer ? std::string(file->Buffer->begin(), file->Buffer->end()) : "";
}
class RamArchive final : public Ship::Archive {
  public:
    Files files;
    std::atomic<int> closes{ 0 };
    std::function<void()> onRead;
    RamArchive(std::string path, Files data) : Ship::Archive(path), files(std::move(data)) {
    }
    bool Open() override {
        for (const auto& [name, bytes] : files)
            IndexFile(name);
        return true;
    }
    bool Close() override {
        ++closes;
        return true;
    }
    bool WriteFile(const std::string&, const std::vector<uint8_t>&) override {
        return false;
    }
    std::shared_ptr<Ship::File> LoadFile(const std::string& name) override {
        auto found = files.find(name);
        if (found == files.end())
            return nullptr;
        if (onRead)
            onRead();
        auto file = std::make_shared<Ship::File>();
        file->Buffer = std::make_shared<std::vector<char>>(found->second.begin(), found->second.end());
        file->IsLoaded = true;
        return file;
    }
    std::shared_ptr<Ship::File> LoadFile(uint64_t hash) override {
        const auto names = ListFiles();
        const auto found = names->find(hash);
        return found == names->end() ? nullptr : LoadFile(found->second);
    }
};
struct CacheProbe : Ship::ResourceManager {
    using Ship::ResourceManager::CheckCache;
};
struct Fixture {
    CacheProbe rm;
    std::shared_ptr<Ship::ArchiveManager> manager;
    Archives privateArchives;
    std::unordered_map<Ship::Archive*, std::shared_ptr<RamArchive>> backends;
    Fixture() {
        rm.Init({}, {}, static_cast<int32_t>(std::thread::hardware_concurrency()));
        manager = rm.GetArchiveManager();
    }
    std::shared_ptr<Ship::Archive> Add(std::string stem, Files files, std::string prefix = "") {
        auto backend = std::make_shared<RamArchive>(stem, std::move(files));
        Hashes reserved;
        // O vetor de GetArchives() vive só no shared_ptr: segurá-lo antes do laço (sem isso, UB no MSVC).
        const auto mounted = manager->GetArchives();
        for (const auto& archive : *mounted)
            for (const auto& [hash, name] : *archive->ListFiles())
                reserved.insert(hash);
        auto wrapper = std::make_shared<ModAssetArchive>(stem, prefix.empty() ? "mod/" + stem + "/" : prefix, reserved,
                                                         false, backend);
        wrapper->Load();
        auto managed = manager->AddArchive(wrapper);
        Require(managed != nullptr, "montagem inicial falhou");
        backends[managed.get()] = backend;
        privateArchives.push_back(managed);
        return managed;
    }
    std::shared_ptr<ModAssetArchive> ReopenRam(const ModAssetArchive& wrapper, const Hashes& aliases) {
        auto& source = const_cast<ModAssetArchive&>(wrapper);
        auto backend = std::make_shared<RamArchive>(source.GetPath(), backends.at(&source)->files);
        auto next = std::make_shared<ModAssetArchive>(source.GetPath(), wrapper.Prefix(), aliases, true, backend);
        next->Load();
        backends[next.get()] = backend;
        return next;
    }
    AliasPlan Plan(const Ship::ArchiveManager::ArchiveSnapshot& snapshot, const Archives& rejected) {
        return PlanAliases(snapshot.archives, privateArchives, rejected,
                           [this](const auto& archive, const auto& aliases) { return ReopenRam(archive, aliases); });
    }
};
class TextResource final : public Ship::IResource {
  public:
    std::string text;
    TextResource(std::string value, std::shared_ptr<Ship::ResourceInitData> init = nullptr)
        : Ship::IResource(init ? init : std::make_shared<Ship::ResourceInitData>()), text(std::move(value)) {
    }
    void* GetRawPointer() override {
        return text.data();
    }
    size_t GetPointerSize() override {
        return text.size();
    }
};
class TextFactory final : public Ship::ResourceFactory {
  public:
    std::function<void()> beforeReturn;
    bool returnNull = false;
    std::shared_ptr<Ship::IResource> ReadResource(std::shared_ptr<Ship::File> file,
                                                  std::shared_ptr<Ship::ResourceInitData> init) override {
        const auto bytes = Bytes(file);
        if (beforeReturn)
            beforeReturn();
        return returnNull ? nullptr : std::make_shared<TextResource>(bytes, init);
    }

  protected:
    bool FileHasValidFormatAndReader(std::shared_ptr<Ship::File>, std::shared_ptr<Ship::ResourceInitData>) override {
        return true;
    }
};
std::shared_ptr<Ship::ResourceInitData> InitData() {
    auto init = std::make_shared<Ship::ResourceInitData>();
    init->Format = RESOURCE_FORMAT_JSON; // Fábrica de teste lê bytes; dispensa parser e cabeçalho binário.
    init->Type = 0x1234abcd;
    init->ResourceVersion = 1;
    return init;
}
std::shared_ptr<TextFactory> Register(Ship::ResourceManager& rm) {
    auto factory = std::make_shared<TextFactory>();
    Require(rm.GetResourceLoader()->RegisterResourceFactory(factory, RESOURCE_FORMAT_JSON, "AliasTest", 0x1234abcd, 1),
            "registro da fabrica falhou");
    return factory;
}

void ResidualAlias() {
    Fixture f;
    auto a = f.Add("a", { { "objects/shared", "A" }, { "objects/shared.meta", "meta A" } });
    auto b = f.Add("b", { { "objects/shared", "B" }, { "objects/shared.meta", "meta B" }, { "audio/foreign", "no" } });
    Require(Bytes(f.manager->LoadFile("objects/shared")) == "A", "RED inicial precisa resolver A");
    Require(!b->HasFile("objects/shared"), "B deveria estar bloqueado antes do aceite");
    auto expected = f.manager->GetArchiveSnapshot();
    auto unchanged = f.Plan(expected, {});
    Require(unchanged.replacements == 0, "sem rejeicao deve manter wrappers");
    auto plan = f.Plan(expected, { a });
    Require(plan.replacements == 1, "B deve ganhar wrapper independente");
    Require(!b->HasFile("objects/shared"), "indice antigo de B foi mutado");
    f.rm.CacheExternalResource("objects/shared", std::make_shared<TextResource>("stale"));
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published), "publicacao falhou");
    Require(Bytes(f.manager->LoadFile("objects/shared")) == "B", "V1: alias residual nao foi transferido A para B");
    Require(Bytes(f.manager->LoadFile(CRC64("objects/shared"))) == "B", "hash e nome divergiram");
    Require(Bytes(f.manager->LoadFile("objects/shared.meta")) == "meta B", "sidecar nao transferido");
    Require(!f.manager->HasFile("mod/a/objects/shared"), "privada rejeitada permaneceu");
    Require(f.manager->HasFile("mod/b/audio/foreign") && !f.manager->HasFile("audio/foreign"), "audio ganhou alias");
    Require(f.manager->LoadFileFromAllLayers("objects/shared").size() == 1, "camadas divergiram");
    Require(f.manager->ListFiles()->size() == published.front()->ListFiles()->size(), "listagem divergente");
    Require(!f.rm.GetCachedResource("objects/shared", true), "cache A permaneceu");
    Require(Bytes(a->LoadFile("objects/shared")) == "A" && f.backends.at(a.get())->closes == 0,
            "snapshot antigo fechado antes do leitor");
    std::cout << "PASS V1: A rejeitado, alias de B, privado, hash, sidecar, camadas, snapshot imutavel\n";
}
void NormalAndFirstWinner() {
    Fixture f;
    auto root = std::make_shared<RamArchive>("root", Files{ { "objects/shared", "root" } });
    root->Load();
    Require(f.manager->AddArchive(root) != nullptr, "raiz falhou");
    auto a = f.Add("a", { { "objects/free", "A" } });
    auto b = f.Add("b", { { "objects/shared", "B" }, { "objects/free", "B" } });
    f.Add("c", { { "objects/shared", "C" }, { "objects/free", "C" } });
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = f.Plan(expected, { a });
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published), "publicacao precedencia");
    Require(root->IsLoaded() && root->closes == 0, "V2: transacao fechou um archive retido");
    Require(Bytes(f.manager->LoadFile("objects/shared")) == "root", "alias sobrepos raiz");
    Require(Bytes(f.manager->LoadFile("objects/free")) == "B", "primeiro sobrevivente deveria ganhar");
    std::cout << "PASS: precedencia da raiz e primeiro sobrevivente\n";
}
void ConflictsAndFailure() {
    Fixture f;
    auto a = f.Add("a", { { "objects/shared", "A" } });
    auto b = f.Add("a", { { "objects/shared", "B" } }, "mod/a/"); // mesmo stem privado
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = f.Plan(expected, { a });
    auto extra = f.Add("extra", { { "textures/extra", "X" } });
    Archives published;
    Require(!f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published), "snapshot obsoleto aceito");
    Require(published.empty() && f.manager->HasFile("mod/extra/textures/extra"),
            "conflito perdeu montagem concorrente");
    auto current = f.manager->GetArchiveSnapshot();
    auto bad = std::make_shared<RamArchive>("bad", Files{});
    Require(!f.manager->ReplaceArchiveBatch(current, { bad }, published), "candidato fechado aceito");
    Require(f.manager->GetArchives()->size() == current.archives.size(), "falha publicou lote parcial");
    const auto beforeFiles = *f.manager->ListFiles();
    auto cached = std::make_shared<TextResource>("preservar");
    f.rm.CacheExternalResource("objects/shared", cached);
    std::shared_ptr<ModAssetArchive> reopened;
    Hashes requestedAliases;
    bool failed = false;
    try {
        PlanAliases(current.archives, f.privateArchives, { a }, [&](const auto& source, const auto& aliases) {
            // Muda apenas o namespace privado: caminho, prefixo e arquivos dos aliases são preservados.
            auto& view = const_cast<ModAssetArchive&>(source);
            auto files = f.backends.at(&view)->files;
            files.emplace("private/new", "D");
            auto changed = std::make_shared<RamArchive>(view.GetPath(), std::move(files));
            requestedAliases = aliases;
            reopened = std::make_shared<ModAssetArchive>(view.GetPath(), source.Prefix(), aliases, true, changed);
            reopened->Load();
            return reopened;
        });
    } catch (const std::runtime_error&) { failed = true; }
    // Fora do catch: um candidato inválido não pode satisfazer a recusa esperada por outro motivo.
    Require(reopened && reopened->IsLoaded(), "candidato reaberto precisa estar carregado");
    Require(reopened->Aliases() == requestedAliases && !requestedAliases.empty(),
            "aliases reabertos divergiram do plano");
    Require(reopened->GetPath() == b->GetPath() &&
                reopened->Prefix() == std::dynamic_pointer_cast<ModAssetArchive>(b)->Prefix(),
            "caminho e prefixo precisam permanecer iguais");
    Require(reopened->HasFile("objects/shared") && Bytes(reopened->LoadFile("objects/shared")) == "B" &&
                reopened->HasFile("mod/a/private/new"),
            "aliases ou arquivo exclusivamente privado ausentes");
    Require(failed, "alteracao de nomes na reabertura deveria abortar");
    const auto after = f.manager->GetArchiveSnapshot();
    Require(after.revision == current.revision && after.archives == current.archives &&
                *f.manager->ListFiles() == beforeFiles && f.rm.GetCachedResource("objects/shared", true) == cached,
            "recusa de nomes originais alterou VFS ou cache");
    Require(f.manager->RemoveArchive(b) == 1 && f.manager->HasFile("mod/a/objects/shared"),
            "remocao por identidade perdeu outro objeto de mesmo caminho/prefixo");
    std::cout << "PASS: conflito CAS, candidato invalido, arquivo alterado, remocao por identidade\n";
}
void LateFactory(bool negative) {
    Fixture f;
    auto a = f.Add("a", { { "objects/shared", "A" } });
    f.Add("b", { { "objects/shared", "B" } });
    auto factory = Register(f.rm);
    factory->returnNull = negative;
    std::promise<void> entered, release;
    auto ready = entered.get_future();
    auto barrier = release.get_future().share();
    factory->beforeReturn = [&] {
        entered.set_value();
        barrier.wait();
    };
    auto worker = std::async(std::launch::async, [&] {
        return f.rm.LoadResourceProcess(Ship::ResourceIdentifier("objects/shared", 42, a), true, InitData());
    });
    // Libera também no caminho de exceção, antes do destrutor do future esperar pelo worker.
    struct Release {
        std::promise<void>& promise;
        ~Release() {
            try {
                promise.set_value();
            } catch (...) {}
        }
    } guard{ release };
    Require(ready.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "fabrica nao iniciou");
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = f.Plan(expected, { a });
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published),
            "publicacao com fabrica pendente");
    release.set_value();
    auto old = worker.get();
    Require(negative ? !old : std::dynamic_pointer_cast<TextResource>(old)->text == "A", "leitura antiga foi revogada");
    const auto line = f.rm.CheckCache(Ship::ResourceIdentifier("objects/shared", 42, a), true);
    Require(line.index() == 0 && std::get<0>(line) == std::remove_cvref_t<decltype(std::get<0>(line))>::NotCached,
            "V3: fabrica antiga repovoou cache positivo ou NotFound");
    factory->beforeReturn = {};
    factory->returnNull = false;
    const auto fresh = f.rm.LoadResourceProcess(Ship::ResourceIdentifier("objects/shared", 42, a), true, InitData());
    Require(std::dynamic_pointer_cast<TextResource>(fresh)->text == "B", "nova consulta nao resolveu B");
    std::cout << "PASS: epoch impede gravacao tardia " << (negative ? "NotFound" : "positiva") << " em owner/parent\n";
}
void ConcurrentRawRead() {
    Fixture f;
    auto a = f.Add("a", { { "objects/shared", "A" } });
    auto b = f.Add("b", { { "objects/shared", "B" } });
    auto backend = f.backends.at(a.get());
    std::promise<void> entered, release;
    auto ready = entered.get_future();
    auto barrier = release.get_future().share();
    backend->onRead = [&] {
        entered.set_value();
        barrier.wait();
    };
    auto reader = std::async(std::launch::async, [&] { return f.manager->LoadFile("objects/shared"); });
    struct Release {
        std::promise<void>& promise;
        ~Release() {
            try {
                promise.set_value();
            } catch (...) {}
        }
    } guard{ release };
    Require(ready.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "leitor nao iniciou");
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = f.Plan(expected, { a });
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published),
            "publicacao com leitor pendente");
    Require(backend->closes == 0, "Close durante leitura anterior");
    Require(Bytes(f.manager->LoadFile("objects/shared")) == "B", "nova leitura durante leitura antiga nao resolveu B");
    release.set_value();
    Require(Bytes(reader.get()) == "A", "leitura antiga nao terminou com A");
    backend->onRead = {};
    expected.archives.clear();
    f.privateArchives.clear();
    a.reset();
    Require(backend->closes == 1, "aposentadoria nao fechou backend ao sair ultimo snapshot");
    std::cout << "PASS V2: leitor em andamento retido, novo leitor B, Close apos ultimo snapshot\n";
}

void SidecarCache() {
    Fixture f;
    auto a = f.Add("a", { { "objects/alias.meta", "A" } });
    auto b = f.Add("b", { { "objects/alias.meta", "B" } });
    auto factory = Register(f.rm);
    f.rm.LoadResourceProcess(Ship::ResourceIdentifier("objects/alias.meta", 77, b), true, InitData());
    f.rm.CacheExternalResource("objects/alias", std::make_shared<TextResource>("A"));
    f.rm.CacheExternalResource("alt/objects/alias", std::make_shared<TextResource>("alt A"));
    f.rm.CacheExternalResource("unrelated", std::make_shared<TextResource>("keep"));
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = f.Plan(expected, { a });
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published), "publicacao meta");
    Require(!f.rm.GetCachedResource("objects/alias", true) && !f.rm.GetCachedResource("alt/objects/alias", true),
            "cache de contraparte meta/alt permaneceu");
    Require(!f.rm.GetCachedResource(Ship::ResourceIdentifier("objects/alias.meta", 77, b), true),
            "outro owner nao invalidado");
    Require(f.rm.GetCachedResource("unrelated", true) != nullptr, "cache nao afetado foi perdido");
    std::cout << "PASS: invalidacao meta, alt, todos owners/parents; preserva nome nao afetado\n";
}

void NegativeDirtyAltCache() {
    Fixture f;
    f.Add("base", { { "objects/shared", "base bytes" } });
    auto factory = Register(f.rm);
    int calls = 0;
    factory->beforeReturn = [&] { ++calls; };
    auto cached = std::make_shared<TextResource>("base ja inicializada");
    f.rm.CacheExternalResource("objects/shared", cached);
    auto dirty = std::make_shared<TextResource>("alternativo antigo");
    dirty->Dirty();
    f.rm.CacheExternalResource("alt/objects/shared", dirty);
    f.rm.SetAltAssetsEnabled(true);
    // Sem rejeitados, publicação ou mudança de epoch. O alternativo não existe, nem como sidecar.
    for (int i = 0; i < 3; ++i)
        Require(f.rm.LoadResourceProcess("objects/shared", false, InitData()) == cached,
                "base limpa deveria voltar do cache");
    std::cout << "Fabrica da base: " << calls << " chamadas em 3 consultas\n";
    Require(calls == 0, "alternativo dirty ilegivel repetiu a fabrica da base limpa");
    const auto line = f.rm.CheckCache("alt/objects/shared", true);
    Require(line.index() == 0 && std::get<0>(line) == std::remove_cvref_t<decltype(std::get<0>(line))>::NotFound,
            "alternativo dirty ilegivel deveria virar NotFound");
    std::cout << "PASS: alternativo dirty ilegivel vira NotFound; base limpa preservada sem repetir fabrica\n";
}

// Caminho de reserva do bootstrap: a redistribuição falhou e os rejeitados saem pelo mesmo lote. A retirada um a um
// (RetirePrivateModArchive) deixava no cache a leitura de A feita por um owner explícito.
void RetirementOnly() {
    Fixture f;
    auto a = f.Add("a", { { "objects/shared", "A" } });
    auto b = f.Add("b", { { "objects/shared", "B" }, { "objects/own", "B own" } });
    auto factory = Register(f.rm);
    Require(Bytes(f.manager->LoadFile("objects/shared")) == "A", "A deveria ter o alias antes da retirada");
    f.rm.LoadResourceProcess(Ship::ResourceIdentifier("objects/shared", 77, a), true, InitData());
    Require(f.rm.GetCachedResource(Ship::ResourceIdentifier("objects/shared", 77, a), true) != nullptr,
            "leitura de A por owner explicito nao entrou no cache");
    auto expected = f.manager->GetArchiveSnapshot();
    auto plan = PlanRetirement(expected.archives, f.privateArchives, { a });
    Require(plan.replacements == 0 && plan.desired.size() + 1 == expected.archives.size(),
            "retirada nao deveria reabrir wrappers");
    Archives published;
    Require(f.rm.PublishArchiveBatch(expected, plan.desired, plan.affected, published), "publicacao da retirada");
    Require(!f.manager->HasFile("objects/shared"), "retirada redistribuiu o alias de A");
    Require(!f.rm.GetCachedResource(Ship::ResourceIdentifier("objects/shared", 77, a), true),
            "cache de A com owner explicito permaneceu");
    Require(Bytes(f.manager->LoadFile("objects/own")) == "B own" &&
                Bytes(f.manager->LoadFile("mod/b/objects/shared")) == "B",
            "B perdeu alias ou nome privado");
    std::cout << "PASS: retirada sem redistribuicao invalida o cache de todos os owners\n";
}

void WriteAssetPack(const std::filesystem::path& path, const std::string& name, const std::string& content) {
    auto* zip = zip_open(path.string().c_str(), ZIP_CREATE | ZIP_EXCL, nullptr);
    Require(zip != nullptr, "criação do pack de teste");
    auto* source = zip_source_buffer(zip, content.data(), content.size(), 0);
    if (!source || zip_file_add(zip, name.c_str(), source, 0) < 0) {
        if (source)
            zip_source_free(source);
        zip_discard(zip);
        throw std::runtime_error("gravação do conteúdo do pack de teste");
    }
    if (zip_close(zip) != 0) {
        zip_discard(zip);
        throw std::runtime_error("fechamento do pack de teste");
    }
}

void ResourcePackDiscoveryAndEngineGate() {
    namespace fs = std::filesystem;
    using namespace SohAssetPacks;
    struct TestDirectory {
        fs::path root = fs::current_path() /
                        ("asset-packs-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        TestDirectory() {
            Require(fs::create_directory(root), "criação da pasta de teste");
        }
        ~TestDirectory() {
            std::error_code error;
            fs::remove_all(root, error);
        }
    } test;
    const auto packs = test.root / "resourcepacks";
    const auto mods = test.root / "mods";
    Require(Discover(packs, mods).archives.empty() && !ShouldEnableExtendedEngine(0), "modo upstream sem conteúdo");

    fs::create_directory(packs);
    WriteAssetPack(packs / "z.o2r", "assets/z", "pack z");
    WriteAssetPack(packs / "a.O2R", "assets/a", "pack a");
    const auto primary = Discover(packs, mods);
    Require(primary.archives.size() == 2 && primary.archives[0].stem == "a" && primary.archives[1].stem == "z" &&
                primary.legacyModsFiles.empty() && !ShouldEnableExtendedEngine(0),
            "resourcepacks em ordem alfabética com motor vanilla");
    Fixture f;
    for (const auto& pack : primary.archives)
        Require(f.manager->AddArchive(pack.path.string()) != nullptr, "montagem real de resource pack");
    Require(Bytes(f.manager->LoadFile("assets/a")) == "pack a" && Bytes(f.manager->LoadFile("assets/z")) == "pack z",
            "conteúdo dos packs disponível na raiz");

    const auto modDir = mods / "exemplo";
    fs::create_directories(modDir / "assets");
    std::ofstream(modDir / "manifest.toml") << "# fixture\n";
    WriteAssetPack(modDir / "assets" / "private.o2r", "assets/private", "privado");
    WriteAssetPack(mods / "legacy.o2r", "assets/legacy", "legado");
    WriteAssetPack(mods / "a.o2r", "assets/a", "duplicado legado");
    const auto discovery = Discover(packs, mods);
    Require(discovery.archives.size() == 3 && discovery.archives.back().path == mods / "legacy.o2r" &&
                discovery.archives.front().path == packs / "a.O2R" &&
                discovery.legacyModsFiles == std::vector<std::string>{ "a.o2r", "legacy.o2r" } &&
                !ShouldEnableExtendedEngine(0),
            "pack legado montável e diagnosticado, duplicata perde para resourcepacks e motor continua vanilla");
    Require(f.manager->AddArchive(discovery.archives.back().path.string()) != nullptr &&
                Bytes(f.manager->LoadFile("assets/legacy")) == "legado" && !f.manager->HasFile("assets/private"),
            "pack legado disponível na raiz e asset privado fora da descoberta pública");
    const auto privateArchives = DiscoverPrivateArchives(mods);
    Require(privateArchives.size() == 1 && privateArchives.front().first == modDir / "assets" / "private.o2r" &&
                privateArchives.front().second == modDir && ShouldEnableExtendedEngine(1),
            "arquivo interno pertence ao mod e o gate liga após carregar o mod");

    // SDK v1 D1: o gate recebe quantos mods carregados pedem o motor estendido, não quantos carregaram.
    auto gate = [](std::initializer_list<std::pair<const char*, const char*>> mods) {
        ShipLua::ModLoadReport report;
        for (const auto& [api, engine] : mods) {
            ShipLua::Manifest manifest;
            manifest.id = std::string("gate.") + std::to_string(report.loadedIds.size());
            manifest.apiRange = api;
            if (engine != nullptr)
                manifest.engine = std::string(engine) == "extended" ? ShipLua::EngineMode::Extended
                                                                     : ShipLua::EngineMode::Upstream;
            report.loadedIds.push_back(manifest.id);
            report.engines.emplace(manifest.id, ShipLua::ResolveEngineMode(manifest));
        }
        return ShouldEnableExtendedEngine(ShipLua::CountExtendedEngineMods(report));
    };
    Require(!gate({}), "D1: nenhum mod -> upstream");
    Require(gate({ { ">=0.5.0 <0.6.0", nullptr } }), "D1: legado sem chave -> estendido");
    Require(!gate({ { ">=1.0 <2.0", nullptr } }), "D1: api >= 1.0 sem chave -> upstream");
    Require(!gate({ { ">=0.5.0 <0.6.0", "upstream" } }), "D1: engine = upstream explícito -> upstream");
    Require(gate({ { ">=1.0 <2.0", "extended" } }), "D1: engine = extended explícito -> estendido");
    Require(!gate({ { ">=1.0 <2.0", nullptr }, { ">=0.5.0 <0.6.0", "upstream" } }),
            "D1: só mods upstream (cosméticos) -> upstream");
    Require(gate({ { ">=1.0 <2.0", "upstream" }, { ">=1.0 <2.0", "extended" } }),
            "D1: um mod estendido entre upstream liga o estendido");
    std::cout << "PASS: resourcepacks, fallback legado, arquivo privado e gate do motor\n";
}

void WriteZipEntries(const std::filesystem::path& path,
                     const std::vector<std::pair<std::string, std::string>>& entries) {
    auto* zip = zip_open(path.string().c_str(), ZIP_CREATE | ZIP_EXCL, nullptr);
    Require(zip != nullptr, "criacao do zip de teste");
    for (const auto& [name, content] : entries) {
        auto* source = zip_source_buffer(zip, content.data(), content.size(), 0);
        if (!source || zip_file_add(zip, name.c_str(), source, 0) < 0) {
            if (source)
                zip_source_free(source);
            zip_discard(zip);
            throw std::runtime_error("gravacao de entrada no zip de teste");
        }
    }
    if (zip_close(zip) != 0) {
        zip_discard(zip);
        throw std::runtime_error("fechamento do zip de teste");
    }
}

std::string ReadFixtureBytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    Require(stream.is_open(), "abertura do arquivo da fixture");
    std::string bytes(std::istreambuf_iterator<char>{ stream }, {});
    Require(!bytes.empty(), "arquivo da fixture nao vazio");
    return bytes;
}

struct PackageLifecycleProbe final : PackageLifecycleService {
    Fixture& fixture;
    std::filesystem::path loadedDirectory;
    std::map<uint64_t, std::shared_ptr<Ship::Archive>> nativeArchives;
    bool readyCalled = false;
    bool unmountedOnShutdown = false;

    explicit PackageLifecycleProbe(Fixture& f) : PackageLifecycleService{ this, OnReady, OnShutdown }, fixture(f) {
    }

    static ShipNativeStatus SHIP_NATIVE_CALL OnReady(void* user, uint64_t* handle) {
        auto& self = *static_cast<PackageLifecycleProbe*>(user);
        auto& manager = *self.fixture.manager;
        self.readyCalled = true;
        if (Bytes(manager.LoadFile(kPrivateMetadata)) != "{\"ok\":true}" ||
            Bytes(manager.LoadFile(kPrivateTexture)) != "PILOT" || manager.HasFile("unbound.json") ||
            manager.HasFile("textures/pilot/diffuse"))
            return SHIP_NATIVE_FAILURE;
        const auto archive = manager.AddArchive((self.loadedDirectory / "provider-owned.o2r").generic_string());
        if (!archive)
            return SHIP_NATIVE_FAILURE;
        *handle = 1;
        self.nativeArchives.emplace(*handle, archive);
        return SHIP_NATIVE_OK;
    }

    static void SHIP_NATIVE_CALL OnShutdown(void* user, uint64_t handle) {
        auto& self = *static_cast<PackageLifecycleProbe*>(user);
        auto& manager = *self.fixture.manager;
        const auto entry = self.nativeArchives.find(handle);
        if (entry == self.nativeArchives.end() || manager.HasFile(kPrivateMetadata) ||
            !std::filesystem::exists(self.loadedDirectory))
            return;
        self.unmountedOnShutdown = RemoveMountedArchive(self.fixture.rm, manager, entry->second);
        self.nativeArchives.erase(entry);
    }

    static constexpr auto kPrivateMetadata = "mod/linkspan.pilot_fixture/unbound.json";
    static constexpr auto kPrivateTexture = "mod/linkspan.pilot_fixture/textures/pilot/diffuse";
};

void ShipmodExtractedPrivateAssetsLifecycle(const std::filesystem::path& providerLibrary) {
    namespace fs = std::filesystem;
    using namespace SohAssetPacks;
    struct TestDirectory {
        // O provedor nativo exige caminho físico; o diretório de build pode ser acessado por uma junção.
        fs::path root =
            fs::canonical(fs::current_path()) /
            ("shipmod-assets-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        TestDirectory() {
            Require(fs::create_directory(root), "criacao da pasta de teste shipmod");
        }
        ~TestDirectory() {
            std::error_code error;
            fs::remove_all(root, error);
        }
    } test;

    const auto packs = test.root / "resourcepacks";
    const auto mods = test.root / "mods";
    const auto cacheRoot = mods / ".shiplua-cache";
    const auto orphanDir = cacheRoot / ".shiplua-package-orphan";
    fs::create_directories(packs);
    fs::create_directories(orphanDir / "assets");
    WriteAssetPack(orphanDir / "assets" / "orphan.o2r", "textures/orphan", "ORPHAN");

    const auto prefix = "mod/linkspan.pilot_fixture/";
    const auto privatePack = test.root / "private.o2r";
    const auto ownedPack = test.root / "owned.o2r";
    const auto rejectedPack = test.root / "rejected.o2r";
    WriteZipEntries(privatePack, { { "textures/pilot/diffuse", "PILOT" }, { "unbound.json", "{\"ok\":true}" } });
    WriteZipEntries(ownedPack, { { "provider/owned", "OWNED" } });
    WriteZipEntries(rejectedPack, { { "textures/rejected", "REJECTED" } });
    const auto manifest = [](std::string_view id) {
        return "id='" + std::string(id) +
               "'\nname='Asset fixture'\nversion='1.0.0'\n"
               "api='>=1.0.0 <2.0.0'\nentrypoint='main.lua'\ngames=['oot']\n";
    };

    WriteZipEntries(mods / "pilot.shipmod",
                    { { "manifest.toml", manifest("linkspan.pilot_fixture") +
                                             "[provider]\nabi_version='1.0'\nwin64='provider.bin'\n"
                                             "linux64='provider.bin'\nmacos='provider.bin'\n" },
                      { "main.lua", R"lua(local ship = require("ship")
assert(ship.native.has("check_ready"))
ship.events.on("game.ready", function()
    local result, err = ship.native.call("check_ready", "")
    assert(result, err and err.message)
end)
)lua" },
                      { "assets/linkspan.pilot_fixture.o2r", ReadFixtureBytes(privatePack) },
                      { "provider-owned.o2r", ReadFixtureBytes(ownedPack) },
                      { "provider.bin", ReadFixtureBytes(providerLibrary) } });
    WriteZipEntries(mods / "reject.shipmod", { { "manifest.toml", manifest("linkspan.reject_fixture") },
                                               { "main.lua", "error('rejected fixture')" },
                                               { "assets/rejected.o2r", ReadFixtureBytes(rejectedPack) } });

    const auto looseDir = mods / "loose_mod";
    fs::create_directories(looseDir / "assets");
    std::ofstream(looseDir / "manifest.toml") << manifest("linkspan.loose_mod");
    std::ofstream(looseDir / "main.lua") << "local ship = require('ship')";
    WriteAssetPack(looseDir / "assets" / "loose.o2r", "textures/loose/tex", "LOOSE");

    const auto publicPacks = Discover(packs, mods);
    Require(publicPacks.archives.empty() && publicPacks.legacyModsFiles.empty(),
            "D7: .shipmod e cache fora da descoberta publica");
    const auto looseArchives = DiscoverPrivateArchives(mods);
    Require(looseArchives.size() == 1 && looseArchives.front().second == looseDir,
            "pre-carga encontra apenas a pasta solta");

    Fixture f;
    auto& manager = *f.manager;
    auto& privateArchives = f.privateArchives;
    privateArchives.push_back(MountModAssetArchive(manager, looseArchives.front().first, "mod/loose/", true));
    Require(privateArchives.back() != nullptr && Bytes(manager.LoadFile("textures/loose/tex")) == "LOOSE",
            "pasta solta preserva alias");
    PackageLifecycleProbe probe(f);
    ShipLua::NativeProviderPolicy policy{};
    policy.enabled = true;
    policy.services = { { "test.package_lifecycle", 1, sizeof(PackageLifecycleService),
                          static_cast<PackageLifecycleService*>(&probe) } };
    ShipLua::LuaApiHostContext context{ "oot", "1.0.0", "0.1.0" };
    auto host = std::make_unique<ShipLua::ModHost>(context, ShipLua::Logger{}, std::move(policy));
    const auto loaded = host->LoadModsFromRoot(mods, cacheRoot);
    if (!loaded.isOk())
        throw std::runtime_error(loaded.message);
    for (const auto& [id, reason] : loaded.value->rejected) {
        if (id != "linkspan.reject_fixture")
            throw std::runtime_error(id + ": " + reason);
    }
    Require(loaded.value->loadedIds.size() == 2 && loaded.value->rejected.contains("linkspan.reject_fixture"),
            "core aceitou pacote e pasta solta, rejeitou pacote com erro de Lua");
    probe.loadedDirectory = loaded.value->loadedDirectories.at("linkspan.pilot_fixture");
    Require(fs::equivalent(probe.loadedDirectory.parent_path(), cacheRoot), "origem e a extracao real do ModHost");
    Require(!probe.readyCalled && !manager.HasFile(PackageLifecycleProbe::kPrivateMetadata),
            "assets extraidos ainda ausentes durante a carga inicial");
    Require(MountLoadedPackageAssets(manager, cacheRoot, *loaded.value, privateArchives) == 1 &&
                privateArchives.size() == 2,
            "somente o pacote carregado ganha montagem pos-carga; sem duplicar pasta solta");
    Require(!manager.HasFile("textures/orphan") && !manager.HasFile("mod/orphan/textures/orphan") &&
                !manager.HasFile("mod/rejected/textures/rejected"),
            "cache orfao e pacote rejeitado ficaram fora do VFS");
    Require(Bytes(manager.LoadFile(std::string(prefix) + "unbound.json")) == "{\"ok\":true}" &&
                !manager.HasFile("unbound.json") && !manager.HasFile("textures/pilot/diffuse"),
            "pacote com sidecar Unbound fica inteiramente no namespace privado");

    ShipLua::EventPayload payload{ { "game_id", context.gameId },
                                   { "host_version", context.hostVersion },
                                   { "runtime_version", context.runtimeVersion },
                                   { "api_version", "0.5.0" } };
    const auto ready = host->DispatchEvent("game.ready", payload);
    Require(ready.isOk() && ready.value->callbacksInvoked == 1 && ready.value->failures.empty() && probe.readyCalled &&
                probe.nativeArchives.size() == 1 && manager.HasFile("provider/owned"),
            "Lua game.ready leu do VFS privado e o provider obteve seu proprio handle");

    UnloadMods(&f.rm, privateArchives, host);
    Require(!host && probe.unmountedOnShutdown && probe.nativeArchives.empty(),
            "shutdown da DLL desmontou o proprio handle apos retirada dos arquivos privados do host");
    Require(!manager.HasFile(PackageLifecycleProbe::kPrivateMetadata) && !manager.HasFile("provider/owned") &&
                !manager.HasFile("textures/loose/tex"),
            "teardown removeu montagens do host e do provider");
    Require(!fs::exists(probe.loadedDirectory) && fs::exists(orphanDir),
            "ModHost removeu o cache do pacote no unload e preservou o cache orfao");
    std::cout << "PASS: ModHost .shipmod -> VFS privado -> Lua game.ready -> shutdown DLL -> limpeza do cache\n";
}
} // namespace
int main(int argc, char** argv) {
    try {
        Require(argc == 2, "informe o caminho da fixture de provider");
        ResidualAlias();
        NormalAndFirstWinner();
        ConflictsAndFailure();
        LateFactory(false);
        LateFactory(true);
        ConcurrentRawRead();
        SidecarCache();
        NegativeDirtyAltCache();
        RetirementOnly();
        ResourcePackDiscoveryAndEngineGate();
        ShipmodExtractedPrivateAssetsLifecycle(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
#endif
