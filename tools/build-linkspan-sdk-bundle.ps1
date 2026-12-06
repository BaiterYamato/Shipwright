#requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$HostRoot,
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')][string]$Version,
    # Opcional: exe congelado do candidato, para não ler um output em rebuild concorrente.
    [string]$HostExecutable
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Require-File([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Arquivo obrigatório ausente: $Path" }
    return (Resolve-Path -LiteralPath $Path).Path
}
function Write-Text([string]$Path, [string]$Content) {
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path)) | Out-Null
    [IO.File]::WriteAllText($Path, $Content, [Text.UTF8Encoding]::new($false))
}
function Hash-Text([string]$Content) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($Content))) -replace '-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
}
function Copy-Required([string]$Source, [string]$Relative) {
    $inputPath = Require-File $Source
    $destination = Join-Path $stage $Relative
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination)) | Out-Null
    Copy-Item -LiteralPath $inputPath -Destination $destination
}
function Cache-Value([string]$Name) {
    $match = [regex]::Match($cacheText, '(?m)^' + [regex]::Escape($Name) + ':[^=]+=(.*)\r?$')
    if (-not $match.Success) { throw "Campo CMake obrigatório ausente: $Name" }
    return $match.Groups[1].Value.TrimEnd("`r")
}
function Compiler-Value([string]$Name) {
    $match = [regex]::Match($compilerText, 'set\(' + [regex]::Escape($Name) + '\s+"([^"]*)"\)')
    if (-not $match.Success) { throw "Metadado do compilador ausente: $Name" }
    return $match.Groups[1].Value
}

$HostRoot = (Resolve-Path -LiteralPath $HostRoot).Path.TrimEnd('\')
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path.TrimEnd('\')
$outputRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir).TrimEnd('\')
# OutDir é explícito. Nesta tarefa todas as execuções usam teste-saida sob o workspace.
if ($outputRoot -eq $HostRoot -or $outputRoot -eq $BuildDir) { throw 'OutDir deve ser uma pasta de artefatos separada, não a raiz das entradas.' }
$coreRoot = Join-Path $HostRoot 'extern/ship-lua'
$sdkFile = Require-File (Join-Path $BuildDir 'native-sdk/Release/OotNativeSdk.cmake')
$layoutFile = Require-File (Join-Path $BuildDir 'native-sdk/oot_layout_id.h')
$exportFile = Require-File (Join-Path $HostRoot 'soh/native-sdk/ExportSdk.cmake')
$layoutMatch = [regex]::Match([IO.File]::ReadAllText($layoutFile), '#define\s+LINKSPAN_OOT_LAYOUT_ID\s+"([0-9a-f]{64})"')
if (-not $layoutMatch.Success) { throw "LINKSPAN_OOT_LAYOUT_ID inválido: $layoutFile" }
$layoutId = $layoutMatch.Groups[1].Value
$sdkText = [IO.File]::ReadAllText($sdkFile)
$definitionsMatch = [regex]::Match($sdkText, 'set\(OOT_NATIVE_COMPILE_DEFINITIONS\s+\[==\[(.*?)\]==\]\)', [Text.RegularExpressions.RegexOptions]::Singleline)
if (-not $definitionsMatch.Success) { throw "OOT_NATIVE_COMPILE_DEFINITIONS ausente: $sdkFile" }
$definitions = $definitionsMatch.Groups[1].Value
if ($definitions -match '(?i)[a-z]:[/\\]|\$<|\$\{') { throw 'Defines não portáveis ou não avaliados no SDK Release.' }

# SDK v1 (D4): o id é o SHA-256 da tabela de layout medida no build (LayoutId.cmake). Confere a tabela do mesmo
# build contra o id; não recalcula um novo id para encobrir drift e não configura/compila o host.
$exportText = [IO.File]::ReadAllText($exportFile)
if (-not $exportText.Contains('soh/native-sdk/LayoutId.cmake')) {
    throw 'Receita de layout desconhecida; revise o empacotador para este ExportSdk.cmake.'
}
$cacheText = [IO.File]::ReadAllText((Require-File (Join-Path $BuildDir 'CMakeCache.txt')))
$compilerFiles = @(Get-ChildItem -LiteralPath (Join-Path $BuildDir 'CMakeFiles') -Filter CMakeCXXCompiler.cmake -Recurse -File)
if ($compilerFiles.Count -ne 1) { throw 'Esperado exatamente um CMakeCXXCompiler.cmake no BuildDir.' }
$compilerText = [IO.File]::ReadAllText($compilerFiles[0].FullName)
$compilerId = Compiler-Value 'CMAKE_CXX_COMPILER_ID'
$compilerVersion = Compiler-Value 'CMAKE_CXX_COMPILER_VERSION'
$pointerSize = Compiler-Value 'CMAKE_CXX_SIZEOF_DATA_PTR'
$platform = Cache-Value 'CMAKE_GENERATOR_PLATFORM'
$flags = Cache-Value 'CMAKE_CXX_FLAGS'
$releaseFlags = Cache-Value 'CMAKE_CXX_FLAGS_RELEASE'
# O CMakeLists raiz sobrepõe a variável normal (não CACHE) antes de ExportSdk.
# O cache sozinho não representa os inputs do hash neste host.
$rootCmake = [IO.File]::ReadAllText((Require-File (Join-Path $HostRoot 'CMakeLists.txt')))
if (-not $rootCmake.Contains('set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")')) {
    throw 'Override Release da receita não reconhecido; exporte metadados de layout no host antes de adaptar.'
}
$releaseFlags = '-O2 -DNDEBUG'
if ($compilerId -ne 'MSVC' -or $pointerSize -ne '8' -or $platform -ne 'x64') { throw 'Este bundle exige SDK Release MSVC Windows x64.' }
$layoutTable = Require-File (Join-Path $BuildDir 'native-sdk/Release/oot_layout_table.txt')
if ((Hash-Text ([IO.File]::ReadAllText($layoutTable).Replace("`r`n", "`n"))) -cne $layoutId) { throw 'Tabela de layout diverge do oot_layout_id.h. Use o SDK do mesmo build.' }

$module = Require-File (Join-Path $coreRoot 'tools/LinkSpanPackaging.psm1')
Import-Module $module -Force
$hostCandidates = @((Join-Path $BuildDir 'x64/Release/soh.exe'), (Join-Path $BuildDir 'Release/soh.exe'), (Join-Path $HostRoot 'x64/Release/soh.exe'))
$hostExecutable = if ($HostExecutable) { Require-File $HostExecutable } else {
    $hostCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
}
if (-not $hostExecutable) { throw 'soh.exe Release obrigatório para vincular o SDK ao host (sem incluir o exe no ZIP).' }
try { $hostBytes = [IO.File]::ReadAllBytes($hostExecutable) }
catch { throw "soh.exe não pode ser lido de forma estável (arquivo em uso/rebuild): $hostExecutable. Use -HostExecutable com a cópia congelada do candidato." }
if (-not ([Text.Encoding]::ASCII.GetString($hostBytes)).Contains($layoutId)) { throw 'soh.exe não contém o layout do SDK.' }
$hostSha = [Security.Cryptography.SHA256]::Create()
try { $hostHash = ([BitConverter]::ToString($hostSha.ComputeHash($hostBytes)) -replace '-', '').ToLowerInvariant() }
finally { $hostSha.Dispose(); $hostBytes = $null }
$zipName = 'LinkSpan-OoT-SDK-' + $Version + '-layout-' + $layoutId.Substring(0, 8) + '-Win64.zip'
$finalZip = Join-Path $outputRoot $zipName
if (Test-Path -LiteralPath $finalZip) { throw "Destino já existe: $finalZip" }
[IO.Directory]::CreateDirectory($outputRoot) | Out-Null
$stage = Join-Path $outputRoot ('.linkspan-sdk-' + [guid]::NewGuid().ToString('N'))
$temporaryZip = $stage + '.zip'
$stagePrefix = $outputRoot + '\.linkspan-sdk-'
if (-not ([IO.Path]::GetFullPath($stage)).StartsWith($stagePrefix, [StringComparison]::OrdinalIgnoreCase)) { throw 'Stage fora de OutDir.' }
[IO.Directory]::CreateDirectory($stage) | Out-Null
try {
    # Raízes explícitas; nenhum include absoluto do OotNativeSdk.cmake é copiado.
    $roots = @(
        @{ source = (Join-Path $HostRoot 'soh/include'); dest = 'include/host/include' },
        @{ source = (Join-Path $HostRoot 'soh/soh/native'); dest = 'include/oot-native' },
        # Serviços versionados fora do layout id (oot_scene_query.h).
        @{ source = (Join-Path $HostRoot 'soh/native-sdk/include'); dest = 'include/oot-native' },
        @{ source = (Join-Path $coreRoot 'include'); dest = 'include' },
        @{ source = (Join-Path $HostRoot 'libultraship/include'); dest = 'include/lus' },
        @{ source = (Join-Path $HostRoot 'soh'); dest = 'include/host' },
        @{ source = (Join-Path $BuildDir 'native-sdk'); dest = 'include' }
    )
    $queue = [Collections.Generic.Queue[string]]::new()
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $seeds = @((Join-Path $HostRoot 'soh/include/z64.h'), (Join-Path $coreRoot 'include/shiplua/native/ship_native_abi.h'), $layoutFile)
    $seeds += @(Get-ChildItem -LiteralPath (Join-Path $HostRoot 'soh/soh/native') -Filter 'oot_*.h' -File | ForEach-Object FullName)
    $seeds += @(Get-ChildItem -LiteralPath (Join-Path $HostRoot 'soh/native-sdk/include') -Filter 'oot_*.h' -File | ForEach-Object FullName)
    foreach ($seed in $seeds) { $queue.Enqueue((Require-File $seed)) }
    # Apenas headers do C/C++ e Windows SDK podem ficar por conta do toolchain.
    $systemHeaders = '^(algorithm|array|atomic|bit|cassert|cctype|cerrno|chrono|cmath|cstddef|cstdint|cstdio|cstdlib|cstring|filesystem|functional|iterator|limits|map|memory|mutex|new|optional|set|span|string|string_view|system_error|thread|tuple|type_traits|unordered_map|utility|vector|assert\.h|float\.h|limits\.h|math\.h|stdarg\.h|stdbool\.h|stddef\.h|stdint\.h|stdio\.h|stdlib\.h|string\.h|windows\.h)$'
    while ($queue.Count -gt 0) {
        $header = $queue.Dequeue()
        if (-not $seen.Add($header)) { continue }
        $mapping = $roots | Where-Object { $header.StartsWith($_.source.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase) } |
            Sort-Object { $_.source.Length } -Descending | Select-Object -First 1
        if (-not $mapping) { throw "Header sem raiz portátil: $header" }
        $relative = $mapping.dest + '/' + $header.Substring($mapping.source.TrimEnd('\').Length + 1).Replace('\', '/')
        Copy-Required $header $relative
        $includes = [regex]::Matches([IO.File]::ReadAllText($header), '(?m)^\s*#\s*include\s*[<"]([^>"]+)[>"]')
        foreach ($inc in $includes) {
            $name = $inc.Groups[1].Value
            if ($name -match $systemHeaders) { continue }
            $search = @((Join-Path ([IO.Path]::GetDirectoryName($header)) $name))
            $search += @($roots | ForEach-Object { Join-Path $_.source $name })
            $dependency = $search | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
            if (-not $dependency) { throw "Include obrigatório '$name' não resolvido em $header" }
            $queue.Enqueue((Resolve-Path -LiteralPath $dependency).Path)
        }
    }

    # ABI do próprio header distribuído; não confundir com a ABI mínima dos exemplos.
    $abiHeader = Require-File (Join-Path $stage 'include/shiplua/native/ship_native_abi.h')
    $abiText = [IO.File]::ReadAllText($abiHeader)
    $abiParts = foreach ($part in @('MAJOR', 'MINOR')) {
        $abiMatches = [regex]::Matches($abiText, '(?m)^[ \t]*#[ \t]*define[ \t]+SHIP_NATIVE_ABI_' + $part + '[ \t]+([0-9]+)[uU]?[ \t]*\r?$')
        if ($abiMatches.Count -ne 1) { throw "Definição numérica única de SHIP_NATIVE_ABI_$part obrigatória: $abiHeader" }
        $abiMatches[0].Groups[1].Value
    }
    $nativeProviderAbi = $abiParts -join '.'

    $configTemplate = @'
# Configuração Release portátil. Nenhuma dependência de link com o host.
set(LinkSpanOotSdk_VERSION "@VERSION@")
set(LinkSpanOotSdk_LAYOUT_ID "@LAYOUT@")
set(LinkSpanOotSdk_HOST_SHA256 "@HOSTHASH@")
set(LinkSpanOotSdk_COMPILER_VERSION "@COMPILER@")
get_filename_component(_linkspan_sdk_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT MSVC OR NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "LinkSpan OoT SDK requer MSVC Windows x64")
endif()
# SDK v1 (D4): compatibilidade validada pelo LINKSPAN_OOT_LAYOUT_ID portátil (sizeof/alignof/offsetof),
# sem trava por versão exata de patch do MSVC. LinkSpanOotSdk_COMPILER_VERSION registra o compilador de referência.
set(OOT_NATIVE_INCLUDE_DIRS
    "${_linkspan_sdk_root}/include"
    "${_linkspan_sdk_root}/include/host/include"
    "${_linkspan_sdk_root}/include/oot-native"
    "${_linkspan_sdk_root}/include/lus"
    "${_linkspan_sdk_root}/include/host")
set(OOT_NATIVE_COMPILE_DEFINITIONS [==[@DEFINITIONS@]==])
if(NOT TARGET LinkSpan::OotSdk)
    add_library(LinkSpan::OotSdk INTERFACE IMPORTED)
    set_target_properties(LinkSpan::OotSdk PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${OOT_NATIVE_INCLUDE_DIRS}"
        INTERFACE_COMPILE_DEFINITIONS "${OOT_NATIVE_COMPILE_DEFINITIONS}"
        INTERFACE_COMPILE_FEATURES cxx_std_20
        INTERFACE_COMPILE_OPTIONS "/utf-8;/Zc:preprocessor;/fp:precise;/fp:except-")
endif()
unset(_linkspan_sdk_root)
'@
    $config = $configTemplate.Replace('@VERSION@', $Version).Replace('@LAYOUT@', $layoutId).Replace('@HOSTHASH@', $hostHash).Replace('@COMPILER@', $compilerVersion).Replace('@DEFINITIONS@', $definitions)
    Write-Text (Join-Path $stage 'lib/cmake/LinkSpanOotSdk/LinkSpanOotSdkConfig.cmake') ($config + "`n")
    # Ponte compatível com exemplos antigos, também relocável.
    Write-Text (Join-Path $stage 'OotNativeSdk.cmake') 'include("${CMAKE_CURRENT_LIST_DIR}/lib/cmake/LinkSpanOotSdk/LinkSpanOotSdkConfig.cmake")'

    # Os demos e mods (DMR, NEI, Shovel, etc.) ficam nos seus próprios repositórios (link-span-examples / branches de mod).
    # O SDK do host entrega apenas o exemplo mínimo independente (API 1.0.0 / ABI 1.4 / layout portátil D4).
    foreach ($file in @('CMakeLists.txt', 'provider.cpp', 'manifest.toml', 'main.lua', 'README.md', 'README.pt-BR.md')) {
        Copy-Required (Join-Path $PSScriptRoot ('sdk-template/provider-example/' + $file)) ('examples/provider-example/' + $file)
    }
    # Guias do core com os irmãos de idioma (x.pt-BR.md no core novo, x.en.md no antigo) e o que eles linkam:
    # a referência gerada, os schemas e as RFCs nativas, nos mesmos caminhos relativos do repositório.
    foreach ($stem in @('writing-mods', 'native-providers', 'shipmod-cli', 'manifest-validator', 'host-integration')) {
        Require-File (Join-Path $coreRoot ('docs/' + $stem + '.md')) | Out-Null
    }
    # O docs/README do core indexa o repositório inteiro (PLAN, coordination...) e não cabe no SDK.
    foreach ($file in (Get-ChildItem -LiteralPath (Join-Path $coreRoot 'docs') -Filter '*.md' -File |
            Where-Object { $_.Name -notlike 'README*' })) {
        Copy-Required $file.FullName ('docs/' + $file.Name)
    }
    foreach ($relative in @('generated/docs/api-reference.md', 'generated/docs/api-reference.pt-BR.md',
            'generated/docs/api-reference.en.md', 'generated/lua/shiplua.lua', 'schema/api.yml', 'schema/events.yml',
            'schema/capabilities.yml', 'schema/manifest.schema.json', 'rfcs/0011-native-provider-runtime.md',
            'rfcs/0015-core-extension-abi.md', 'rfcs/0021-native-hooks.md', 'rfcs/0023-native-escape-hatch.md',
            'rfcs/0024-native-crash-attribution.md', 'rfcs/0025-mod-menu.md', 'rfcs/0026-oot-randomizer-item-hints.md')) {
        $source = Join-Path $coreRoot $relative
        if (Test-Path -LiteralPath $source -PathType Leaf) { Copy-Required $source $relative }
    }
    foreach ($dir in @('api', 'architecture')) {
        foreach ($file in (Get-ChildItem -LiteralPath (Join-Path $coreRoot ('docs/' + $dir)) -Filter '*.md' -Recurse -File)) {
            Copy-Required $file.FullName ('docs/' + $dir + '/' + $file.Name)
        }
    }
    foreach ($file in @('0021-native-hooks.md', '0023-native-escape-hatch.md', '0024-native-crash-attribution.md')) {
        Copy-Required (Join-Path $coreRoot ('rfcs/' + $file)) ('docs/rfcs/' + $file)
    }
    foreach ($file in @('shipmod.py', 'LinkSpanPackaging.psm1')) { Copy-Required (Join-Path $coreRoot ('tools/' + $file)) ('tools/' + $file) }
    foreach ($file in @('package-linkspan-mod.ps1', 'linkspan-zip.ps1', 'scan-protected-content.py')) { Copy-Required (Join-Path $HostRoot ('tools/' + $file)) ('tools/' + $file) }
    foreach ($file in @('README.md', 'README.pt-BR.md', 'AUTHOR-GUIDE.md', 'AUTHOR-GUIDE.pt-BR.md',
            'OOT-NATIVE-CONTRACT.md', 'OOT-NATIVE-CONTRACT.pt-BR.md', 'SERVICES.md', 'SERVICES.pt-BR.md', 'NOTICE.md')) {
        Copy-Required (Join-Path $PSScriptRoot ('sdk-template/' + $file)) $file
    }
    Copy-Required (Join-Path $HostRoot 'soh/native-sdk/README.md') 'docs/oot-native-sdk-source.md'
    Copy-Required (Join-Path $HostRoot 'libultraship/LICENSE') 'licenses/libultraship-LICENSE.txt'
    # CC0 do trabalho do Link-Span; NOTICE.md (do template) separa os headers do Shipwright e do libultraship.
    Copy-Required (Join-Path $HostRoot 'docs/licensing/LICENSE-PACKAGE.txt') 'LICENSE'
    # O native-providers do core antigo ainda diz que nenhum host integra os providers; o novo não diz.
    $nativeDoc = Join-Path $stage 'docs/native-providers.md'
    $historical = [IO.File]::ReadAllText($nativeDoc)
    if ($historical.Contains('ainda não foi integrada')) {
        Write-Text $nativeDoc ("> Bundle note: the OoT host already integrates the native services. The sentence below about the missing integration is historical; see ../OOT-NATIVE-CONTRACT.md.`n`n" + $historical)
    }
    $metadata = [ordered]@{
        schemaVersion = 1; packageType = 'linkspan.oot.sdk'; version = $Version; game = 'oot'; platform = 'windows-x64'
        configuration = 'Release'; nativeProviderAbi = $nativeProviderAbi; ootLayoutId = $layoutId
        hostSha256 = $hostHash; hostRequired = 'Shipwright 9.3.0 with the matching Link-Span overlay'
        compiler = [ordered]@{ id = $compilerId; version = $compilerVersion; pointerSize = 8; runtime = 'MultiThreaded'; layoutHashFlags = $flags; layoutHashReleaseFlags = $releaseFlags }
        importLibraries = @(); headerCount = $seen.Count
        limitations = @('Demos de código (Shovel, item, hooks...) ficam em https://github.com/BaiterYamato/link-span-examples', 'shipmod validate usa a checagem estrutural sem o validador C++', 'shipmod test requer o runner externo', 'Sem pacote nativo de conformidade completo; examples/provider-example é o probe mínimo')
    }
    Write-Text (Join-Path $stage 'linkspan-sdk.json') (($metadata | ConvertTo-Json -Depth 8) + "`n")
    # Módulo existente é útil como guarda ROM-free, não como empacotador de SDK.
    Assert-LinkSpanPackageIsRomFree -Path $stage | Out-Null
    $stageRoot = $stage.TrimEnd('\') + '\'
    $names = [string[]]@(Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object { $_.FullName.Substring($stageRoot.Length).Replace('\', '/') })
    [Array]::Sort($names, [StringComparer]::Ordinal)
    $hashLines = foreach ($name in $names) { (Get-FileHash -LiteralPath (Join-Path $stage $name) -Algorithm SHA256).Hash.ToLowerInvariant() + '  ' + $name }
    Write-Text (Join-Path $stage 'checksums.sha256') (($hashLines -join "`n") + "`n")
    . (Join-Path $HostRoot 'tools/linkspan-zip.ps1')
    New-LinkSpanZip -Source $stage -Destination $temporaryZip
    Move-Item -LiteralPath $temporaryZip -Destination $finalZip
    [ordered]@{ outputPath = $finalZip; sha256 = (Get-FileHash -LiteralPath $finalZip -Algorithm SHA256).Hash.ToLowerInvariant(); layoutId = $layoutId; hostSha256 = $hostHash; headers = $seen.Count; entries = $names.Count + 1 } | ConvertTo-Json
}
finally {
    # Nunca remove caminhos calculados sem conferir que são temporários em OutDir.
    foreach ($temporary in @($stage, $temporaryZip)) {
        $checked = [IO.Path]::GetFullPath($temporary)
        if (-not $checked.StartsWith($stagePrefix, [StringComparison]::OrdinalIgnoreCase)) { throw "Limpeza recusada: $checked" }
        if (Test-Path -LiteralPath $checked) { Remove-Item -LiteralPath $checked -Recurse -Force }
    }
}
