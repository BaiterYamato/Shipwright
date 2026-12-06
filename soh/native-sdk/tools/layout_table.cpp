// SDK v1 (D4): sonda do layout id portátil.
//
// Compilada com os mesmos include dirs e definições que o SDK entrega aos mods (OotNativeSdk.cmake), define um
// objeto de cada struct/union exposta (lista gerada por layout_roots.py) e lê o próprio PDB pela dbghelp. A saída é
// uma tabela de texto com tamanho e alinhamento das raízes e, para cada tipo alcançado (membros por valor, arrays e
// ponteiros — é assim que entram os tipos do libultraship), o offset, os bits e o tipo de cada campo. O layout id é
// o SHA-256 dessa tabela (LayoutId.cmake): sem caminhos, sem versão do compilador e sem texto de header, então
// comentário e formatação não mudam o id; campo, tamanho, empacotamento ou arquitetura mudam.
//
// Uso: oot_layout_table <saida.txt>
// LSP_LAYOUT_PACK: só para o teste oot_native_layout_id provar que empacotamento muda o id (/Zp global quebraria
// os headers do Windows/dbghelp).
#ifdef LSP_LAYOUT_PACK
#pragma pack(push, LSP_LAYOUT_PACK)
#endif
#define LSP_LAYOUT_HEADERS
#include "oot_layout_probe.inc"
#undef LSP_LAYOUT_HEADERS
#ifdef LSP_LAYOUT_PACK
#pragma pack(pop)
#endif

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "dbghelp.lib")

#pragma warning(push)
#pragma warning(disable : 4200 4815)
#define LSP_ROOT(T) __if_exists(T) { T lsp_root_##T{}; }
#include "oot_layout_probe.inc"
#undef LSP_ROOT
#pragma warning(pop)

namespace {

// Valores de cvconst.h (DIA SDK), que o dbghelp.h não declara.
enum : DWORD {
    kTagData = 7,
    kTagUDT = 11,
    kTagEnum = 12,
    kTagFunctionType = 13,
    kTagPointer = 14,
    kTagArray = 15,
    kTagBaseType = 16,
    kTagTypedef = 17,
};
enum : DWORD { kBtVoid = 1, kBtFloat = 8 };
enum : DWORD { kUdtClass = 1, kUdtUnion = 2 };
enum : DWORD { kDataIsMember = 7 };
struct Root {
    std::string name;
    size_t size;
    size_t align;
    const void* object;
};

HANDLE gProcess;
DWORD64 gBase;

template <typename T> bool Info(DWORD type, IMAGEHLP_SYMBOL_TYPE_INFO what, T* out) {
    return SymGetTypeInfo(gProcess, gBase, type, what, out) != FALSE;
}

std::string Name(DWORD type) {
    WCHAR* wide = nullptr;
    if (!Info(type, TI_GET_SYMNAME, &wide) || !wide) return {};
    std::string text;
    for (const WCHAR* c = wide; *c; ++c) text.push_back(*c < 0x80 ? static_cast<char>(*c) : '?');
    LocalFree(wide);
    return text;
}

DWORD Tag(DWORD type) {
    DWORD tag = 0;
    Info(type, TI_GET_SYMTAG, &tag);
    return tag;
}

ULONG64 Length(DWORD type) {
    ULONG64 length = 0;
    Info(type, TI_GET_LENGTH, &length);
    return length;
}

DWORD Child(DWORD type) {
    DWORD next = 0;
    Info(type, TI_GET_TYPEID, &next);
    return next;
}

bool Anonymous(const std::string& name) {
    return name.empty() || name.front() == '<' || name.find("<unnamed") != std::string::npos ||
           name.find("__unnamed") != std::string::npos || name.find("<anonymous") != std::string::npos;
}

std::vector<DWORD> Children(DWORD type) {
    DWORD count = 0;
    if (!Info(type, TI_GET_CHILDRENCOUNT, &count) || count == 0) return {};
    std::vector<char> buffer(sizeof(TI_FINDCHILDREN_PARAMS) + count * sizeof(ULONG));
    auto* params = reinterpret_cast<TI_FINDCHILDREN_PARAMS*>(buffer.data());
    params->Count = count;
    params->Start = 0;
    if (!Info(type, TI_FINDCHILDREN, params)) return {};
    return std::vector<DWORD>(params->ChildId, params->ChildId + count);
}

class Walker {
  public:
    // Definições completas por nome: o PDB pode citar uma forward reference (tamanho 0) no lugar do tipo.
    std::map<std::string, DWORD> definitions;

    std::string Udt(DWORD type, const std::string& suggested) {
        std::string name = Name(type);
        if (Anonymous(name)) {
            const auto known = mAnonymous.find(type);
            if (known != mAnonymous.end()) return known->second;
            name = suggested;
            mAnonymous.emplace(type, name);
        } else if (Length(type) == 0 && Children(type).empty()) {
            const auto found = definitions.find(name);
            if (found != definitions.end()) type = found->second;
        }
        if (mSeen.insert(name).second) mQueue.push_back({ type, name });
        return name;
    }

    std::string Describe(DWORD type, const std::string& path) {
        switch (Tag(type)) {
            case kTagBaseType: {
                DWORD base = 0;
                Info(type, TI_GET_BASETYPE, &base);
                const char kind = base == kBtFloat ? 'f' : base == kBtVoid ? 'v' : 'i';
                return std::string(1, kind) + std::to_string(Length(type));
            }
            case kTagPointer:
                return "p" + std::to_string(Length(type)) + ">" + Shallow(Child(type), path + "*");
            case kTagArray: {
                DWORD count = 0;
                Info(type, TI_GET_COUNT, &count);
                return "a" + std::to_string(count) + "[" + Describe(Child(type), path + "[]") + "]";
            }
            case kTagUDT:
                return UdtKind(type) + ":" + Udt(type, path);
            case kTagEnum:
                return "e" + std::to_string(Length(type));
            case kTagFunctionType:
                return "fn";
            case kTagTypedef:
                return Describe(Child(type), path);
            default:
                return "t" + std::to_string(Tag(type));
        }
    }

    std::string Shallow(DWORD type, const std::string& path) {
        const DWORD tag = Tag(type);
        if (tag == kTagTypedef) return Shallow(Child(type), path);
        if (tag == kTagUDT || tag == kTagArray || tag == kTagPointer) return Describe(type, path);
        if (tag == kTagFunctionType) return "fn";
        return Describe(type, path);
    }

    static std::string UdtKind(DWORD type) {
        DWORD kind = 0;
        Info(type, TI_GET_UDTKIND, &kind);
        return kind == kUdtUnion ? "u" : kind == kUdtClass ? "c" : "s";
    }

    void Drain(std::map<std::string, std::string>& out) {
        while (!mQueue.empty()) {
            const auto [type, name] = mQueue.front();
            mQueue.pop_front();
            std::ostringstream text;
            text << "type " << name << ' ' << UdtKind(type) << " size=" << Length(type) << '\n';
            for (const DWORD child : Children(type)) {
                if (Tag(child) != kTagData) continue;
                DWORD kind = 0;
                if (!Info(child, TI_GET_DATAKIND, &kind) || kind != kDataIsMember) continue;
                DWORD offset = 0;
                Info(child, TI_GET_OFFSET, &offset);
                const std::string field = Name(child);
                text << "  " << offset;
                DWORD bit = 0;
                if (Info(child, TI_GET_BITPOSITION, &bit)) text << ':' << bit << '+' << Length(child);
                text << ' ' << (field.empty() ? "<anon>" : field) << ' '
                     << Describe(Child(child), name + "." + (field.empty() ? "<anon>" : field)) << '\n';
            }
            out[name] = text.str();
        }
    }

    void Seed(DWORD type, const std::string& name) {
        mAnonymous.emplace(type, name);
        if (mSeen.insert(name).second) mQueue.push_back({ type, name });
    }

  private:
    struct Pending {
        DWORD type;
        std::string name;
    };
    std::deque<Pending> mQueue;
    std::set<std::string> mSeen;
    std::map<DWORD, std::string> mAnonymous;
};

BOOL CALLBACK CollectDefinition(PSYMBOL_INFO symbol, ULONG, PVOID context) {
    auto& definitions = *static_cast<std::map<std::string, DWORD>*>(context);
    if (symbol->Tag == kTagUDT && symbol->Size > 0 && !Anonymous(symbol->Name)) {
        definitions.emplace(symbol->Name, symbol->TypeIndex);
    }
    return TRUE;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "uso: oot_layout_table <saida.txt>\n");
        return 2;
    }
    std::vector<Root> roots;
    std::vector<std::string> missing;
#define LSP_ROOT(T)                                                                  \
    __if_exists(T) { roots.push_back({ #T, sizeof(T), alignof(T), &lsp_root_##T }); } \
    __if_not_exists(T) { missing.push_back(#T); }
#include "oot_layout_probe.inc"
#undef LSP_ROOT

    gProcess = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    if (!SymInitializeW(gProcess, nullptr, FALSE)) {
        std::fprintf(stderr, "SymInitialize falhou: %lu\n", GetLastError());
        return 1;
    }
    WCHAR exe[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    const DWORD64 image = reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr));
    gBase = SymLoadModuleExW(gProcess, nullptr, exe, nullptr, image, 0, nullptr, 0);
    IMAGEHLP_MODULEW64 module{ sizeof(module) };
    if (!gBase || !SymGetModuleInfoW64(gProcess, gBase, &module) || module.SymType != SymPdb || !module.TypeInfo) {
        std::fprintf(stderr, "PDB com tipos não encontrado para a sonda (link com /DEBUG:FULL)\n");
        return 1;
    }

    Walker walker;
    SymEnumTypes(gProcess, gBase, CollectDefinition, &walker.definitions);
    std::sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) { return a.name < b.name; });
    std::ostringstream head;
    head << "linkspan-layout-table 1\n";
#if defined(_M_X64) || defined(__x86_64__)
    head << "arch x86_64\n";
#elif defined(_M_ARM64) || defined(__aarch64__)
    head << "arch arm64\n";
#else
    head << "arch other\n";
#endif
    head << "pointer " << sizeof(void*) << '\n';
    std::vector<char> storage(sizeof(SYMBOL_INFO) + MAX_SYM_NAME);
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(storage.data());
    for (const auto& root : roots) {
        std::fill(storage.begin(), storage.end(), char(0));
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = MAX_SYM_NAME;
        DWORD64 displacement = 0;
        if (!SymFromAddr(gProcess, reinterpret_cast<DWORD64>(root.object), &displacement, symbol) ||
            displacement != 0) {
            std::fprintf(stderr, "sem símbolo para a raiz %s\n", root.name.c_str());
            return 1;
        }
        DWORD type = symbol->TypeIndex;
        while (Tag(type) == kTagTypedef) type = Child(type);
        if (Tag(type) != kTagUDT || Length(type) != root.size) {
            std::fprintf(stderr, "tipo da raiz %s não confere com sizeof (%llu != %zu)\n", root.name.c_str(),
                         static_cast<unsigned long long>(Length(type)), root.size);
            return 1;
        }
        head << "root " << root.name << " size=" << root.size << " align=" << root.align << '\n';
        walker.Seed(type, root.name);
    }
    std::map<std::string, std::string> types;
    walker.Drain(types);
    std::ofstream out(argv[1], std::ios::binary | std::ios::trunc);
    out << head.str();
    for (const auto& [name, text] : types) out << text;
    out.close();
    if (!out) {
        std::fprintf(stderr, "não consegui gravar %s\n", argv[1]);
        return 1;
    }
    std::printf("layout table: %zu raízes, %zu tipos, %zu nomes ausentes nesta configuração\n", roots.size(),
                types.size(), missing.size());
    SymCleanup(gProcess);
    return 0;
}
