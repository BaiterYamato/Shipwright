[CmdletBinding()]
param(
    [string]$ProviderDirectory = 'build\nei-core-native\mod\provider',
    [string]$Validator = 'build\x64\ship-lua\Release\shiplua_manifest_validator.exe',
    [string]$LayoutHeader = 'build\x64\native-sdk\oot_layout_id.h',
    [string]$JsonLicense = '..\shipwright-limpo\Shipwright\build\x64\vcpkg\installed\x64-windows-static\share\nlohmann-json\copyright',
    [string]$OutputDirectory = 'build\nei-core',
    [string]$HostExecutable = 'x64\Release\soh.exe',
    [string]$HostSymbols = 'x64\Release\soh.symbols',
    # Saída do tools/build-nei-assets.py: nei-assets-<componente>.o2r e nei-assets-manifest.json.
    [string]$AssetsDirectory = 'build\nei-assets',
    # full: core+SM64+SSBB, conferido contra oot.o2r e mm.o2r. oot (RC11): core+SSBB, sem MM.
    [ValidateSet('full', 'oot')]
    [string]$Profile = 'full',
    # No perfil oot, reconferir os bytes contra as mesmas bases; nunca recebe MM.
    [string[]]$BaseArchive = @(),
    [string]$Python = 'python',
    # O mod de exemplo como pacote próprio, para testar o serviço em jogo; o fonte dele já vai no .shipmod.
    [switch]$Demo
)

# NEI-016: o .shipmod único do coremod Not Enough Items (linkspan.nei). Leva:
# - DLL, Lua e o header público de add-ons;
# - os assets do fork (modelos, ícones, texturas) em assets/, que a DLL monta de dentro do pacote (NEI-BUNDLE-001);
# - guia de instalação e de add-ons, componentes e licenças;
# - o fonte do add-on de exemplo.
# Ao lado do pacote fica o relatório com SHA-256 de cada arquivo.
# O código de itens do fork NEI chama o soh.exe pelo acesso interno "nei-core" (SDK v1 D13, ABI 1.4): o manifesto
# leva o layout id do host e o SHA-256 do patch-pins.json, não o SHA-256 do executável. Outro build do mesmo layout
# aceita o pacote; uma função sobreposta que mudou no host recusa os desvios (o host compara os pins).
# Os assets vêm do fork NEI (skijer/Shipwright, branch Not-Enough-Items, c29262b), que não declara licença; o
# NOTICE.md e o docs/LICENSES.md do pacote dizem a origem.

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Resolve-InputFile([string]$Path, [string]$Label) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Label not found: $Path"
    }
    return (Resolve-Path -LiteralPath $Path).Path
}

function Write-Utf8NoBom([string]$Path, [string]$Content) {
    [System.IO.File]::WriteAllText($Path, $Content, [System.Text.UTF8Encoding]::new($false))
}

. (Join-Path $PSScriptRoot 'linkspan-zip.ps1')

function New-DeterministicZip([string]$Source, [string]$Destination) {
    New-LinkSpanZip -Source $Source -Destination $Destination
}

$version = '0.3.26'
$coreDll = Resolve-InputFile (Join-Path $ProviderDirectory 'linkspan_nei_core.dll') 'NEI core DLL'
# SDK v1 (D13): pin de cada função do host que o fork sobrepõe, gerado no build do NEI (fork/gen_internal_list.py).
$pinsFile = Resolve-InputFile (Join-Path $ProviderDirectory 'patch-pins.json') 'NEI patch pins'
$pinsSha256 = (Get-FileHash -LiteralPath $pinsFile -Algorithm SHA256).Hash.ToLowerInvariant()

# Assets: manifesto da versão/perfil atual; full confere oot.o2r + mm.o2r, oot só as bases OoT. Textura igual à
# do jogo vira referência ao caminho do jogo, não cópia; cada .o2r deve bater com o SHA-256. Uma pasta velha
# ou gerada sem os arquivos do jogo falha aqui, não no jogo.
# Só vão os componentes que a DLL usa (ComponentOf em fork/fork_items.c): formas e rede não entram na DLL.
$bundledComponents = if ($Profile -eq 'oot') { @('core', 'expansion.ssbb') } else { @('core', 'expansion.sm64', 'expansion.ssbb') }
$assetsManifestFile = Resolve-InputFile (Join-Path $AssetsDirectory 'nei-assets-manifest.json') 'NEI assets manifest'
$assetsManifest = [System.IO.File]::ReadAllText($assetsManifestFile, [System.Text.Encoding]::UTF8) | ConvertFrom-Json
$generatorText = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'build-nei-assets.py') -Raw
$generatorVersion = [regex]::Match($generatorText, '(?m)^VERSION = "([^"]+)"').Groups[1].Value
if ($assetsManifest.version -ne $generatorVersion) {
    throw "Assets do NEI na versão $($assetsManifest.version); o gerador está na $generatorVersion. Gere de novo: $AssetsDirectory"
}
if ($assetsManifest.profile -cne $Profile) {
    throw "Perfil de assets $($assetsManifest.profile) diverge do pacote $Profile"
}
if ($Profile -eq 'oot') {
    # Gate independente sobre os .o2r finais: hashes por recurso, cópias, overrides e fechamento
    # transitivo. Não confia em game_copies=[] nem esconde code_mm do relatório.
    $verifyArgs = @('-B', (Join-Path $PSScriptRoot 'build-nei-assets.py'), '--profile', 'oot',
                    '--verify-assets', $AssetsDirectory)
    foreach ($base in $BaseArchive) { $verifyArgs += @('--base', (Resolve-InputFile $base 'Base OoT')) }
    & $Python @verifyArgs
    if ($LASTEXITCODE -ne 0) { throw 'Assets do perfil oot recusados pela verificação independente' }
}
$checked = @($assetsManifest.game_data.checked_against)
$requiredGames = if ($Profile -eq 'oot') { @('oot.o2r') } else { @('oot.o2r', 'mm.o2r') }
foreach ($game in $requiredGames) {
    if ($checked -notcontains $game) {
        throw "Assets do NEI gerados sem conferir o $game (--base/--mm do build-nei-assets.py): $AssetsDirectory"
    }
}
$assetFiles = @()
foreach ($name in $bundledComponents) {
    $component = $assetsManifest.components.$name
    if (-not $component) {
        throw "Manifesto sem o componente ${name}: $assetsManifestFile"
    }
    $copies = @($component.game_copies)
    if ($copies.Count -gt 0) {
        throw "O componente $name leva $($copies.Count) cópia(s) de textura do jogo (ex.: $($copies[0].path) = $($copies[0].game))"
    }
    $archive = Resolve-InputFile (Join-Path $AssetsDirectory $component.archive) "NEI assets ($name)"
    $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($hash -ne $component.sha256) {
        throw "SHA-256 de $archive não bate com o manifesto ($hash, esperado $($component.sha256))"
    }
    $assetFiles += $archive
}
# O manifesto do pacote descreve só o que vai nele.
$packageManifest = [ordered]@{
    format = $assetsManifest.format
    version = $assetsManifest.version
    source = $assetsManifest.source
    license = $assetsManifest.license
    profile = $Profile
    bases = @($assetsManifest.bases)
    excluded_components = @($assetsManifest.excluded_components)
    game_data = [ordered]@{
        checked_against = $checked
        replaced = @($assetsManifest.game_data.replaced | Where-Object { $bundledComponents -contains $_.component })
    }
    components = [ordered]@{}
    files = @($assetsManifest.files | Where-Object { $bundledComponents -contains $_.component })
}
foreach ($name in $bundledComponents) {
    $packageManifest.components[$name] = $assetsManifest.components.$name
}
if ($Profile -eq 'oot') { $packageManifest.code_audit = $assetsManifest.code_audit }
# As formas e rede geradas no perfil full também não fazem parte deste pacote.
foreach ($entry in $assetsManifest.components.PSObject.Properties) {
    if ($bundledComponents -notcontains $entry.Name -and
        -not @($packageManifest.excluded_components | Where-Object { $_.component -eq $entry.Name }).Count) {
        $packageManifest.excluded_components += [pscustomobject]@{
            component = $entry.Name; reason = 'fora do ComponentOf da DLL; não empacotado'
        }
    }
}
$validatorExe = Resolve-InputFile $Validator 'Link-Span validator'
$jsonCopyright = Resolve-InputFile $JsonLicense 'nlohmann/json license'
$layoutText = Get-Content -LiteralPath (Resolve-InputFile $LayoutHeader 'Layout id header') -Raw
$layoutMatch = [regex]::Match($layoutText, 'LINKSPAN_OOT_LAYOUT_ID "([0-9a-f]{64})"')
if (-not $layoutMatch.Success) {
    throw "Layout id not found in $LayoutHeader"
}
$layout = $layoutMatch.Groups[1].Value.Substring(0, 8)
$fingerprint = (Get-FileHash -LiteralPath (Resolve-InputFile $HostExecutable 'Host executable') -Algorithm SHA256).Hash.ToLowerInvariant()
$symbolsFile = Resolve-InputFile $HostSymbols 'Host symbols'
$symbolsHeader = @(Get-Content -LiteralPath $symbolsFile -TotalCount 2)
if ($symbolsHeader.Count -ne 2 -or $symbolsHeader[0] -ne 'linkspan-symbols 1' -or
    $symbolsHeader[1] -ne "sha256 $fingerprint") {
    throw "soh.symbols não corresponde ao soh.exe ($fingerprint): $symbolsFile"
}

$sourceRoot = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path 'soh\native-sdk\nei-core'))
$packageRoot = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutputDirectory))
$staging = Join-Path $packageRoot 'staging'
$coreStage = Join-Path $staging 'nei'
if (Test-Path -LiteralPath $staging) {
    Remove-Item -LiteralPath $staging -Recurse -Force
}
foreach ($directory in @('provider', 'assets', 'include\linkspan\nei', 'docs\examples\heart-seeds')) {
    [System.IO.Directory]::CreateDirectory((Join-Path $coreStage $directory)) | Out-Null
}
Copy-Item -LiteralPath $symbolsFile -Destination (Join-Path $packageRoot 'soh.symbols') -Force

$coreManifest = @'
id = "linkspan.nei"
name = "Not Enough Items (Link-Span)"
version = "__VERSION__"
api = ">=0.5.0 <0.6.0"
entrypoint = "main.lua"
games = ["oot"]
kind = "core_extension"
load_phase = "pre_game"
description = "Not Enough Items items, an extra inventory page, and the linkspan.nei.items service for add-ons."

[provider]
abi_version = "1.4"
win64 = "provider/linkspan_nei_core.dll"
host_layout_id = "__LAYOUT__"
internal_access = "nei-core"
patch_pins = "provider/patch-pins.json"
patch_pins_sha256 = "__PINS_SHA256__"
'@
Write-Utf8NoBom (Join-Path $coreStage 'manifest.toml') $coreManifest.Replace('__VERSION__', $version).Replace(
    '__LAYOUT__', $layoutMatch.Groups[1].Value).Replace('__PINS_SHA256__', $pinsSha256)
Copy-Item -LiteralPath (Join-Path $sourceRoot 'core-main.lua') -Destination (Join-Path $coreStage 'main.lua')
Copy-Item -LiteralPath $coreDll -Destination (Join-Path $coreStage 'provider\linkspan_nei_core.dll')
Copy-Item -LiteralPath $pinsFile -Destination (Join-Path $coreStage 'provider\patch-pins.json')
# A DLL procura <pacote>/assets antes de <jogo>/nei-assets (assets.cpp).
foreach ($archive in $assetFiles) {
    Copy-Item -LiteralPath $archive -Destination (Join-Path $coreStage 'assets')
}
Write-Utf8NoBom (Join-Path $coreStage 'assets\nei-assets-manifest.json') ($packageManifest | ConvertTo-Json -Depth 6)
Copy-Item -LiteralPath (Join-Path $sourceRoot 'include\linkspan\nei\nei_items.h') `
    -Destination (Join-Path $coreStage 'include\linkspan\nei\nei_items.h')
Copy-Item -LiteralPath (Join-Path $sourceRoot 'README.md') -Destination (Join-Path $coreStage 'docs\README.md')
if ($Profile -eq 'oot') {
    $readme = Join-Path $coreStage 'docs\README.md'
    $profileNote = "> **Package profile: oot (RC11).** It bundles the core and expansion.ssbb assets only. The SM64 (Mario) " +
        "expansion, the MM forms and every item that needs Majora's Mask assets are left out. Where this guide mentions " +
        "MM or SM64, it describes the full profile; see docs/components.json and the assets manifest.`n`n"
    Write-Utf8NoBom $readme ($profileNote + [IO.File]::ReadAllText($readme, [Text.Encoding]::UTF8))
}
# Licença (CC0 do trabalho do Link-Span) e atribuição do que o pacote porta.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\docs\licensing\LICENSE-PACKAGE.txt') -Destination (Join-Path $coreStage 'LICENSE')
Copy-Item -LiteralPath (Join-Path $sourceRoot 'NOTICE.md') -Destination (Join-Path $coreStage 'NOTICE.md')

# Add-on de exemplo: só o fonte. Quem quiser o binário compila contra o SDK do mesmo layout id.
$demoManifest = @'
id = "linkspan.nei-demo"
name = "Not Enough Items Demo"
version = "__VERSION__"
api = ">=0.5.0 <0.6.0"
entrypoint = "main.lua"
games = ["oot"]

[provider]
abi_version = "1.2"
win64 = "provider/linkspan_nei_demo.dll"

[dependencies]
"linkspan.nei" = ">=0.3.0 <0.4.0"
'@.Replace('__VERSION__', $version)
$example = Join-Path $coreStage 'docs\examples\heart-seeds'
Write-Utf8NoBom (Join-Path $example 'manifest.toml') $demoManifest
Copy-Item -LiteralPath (Join-Path $sourceRoot 'demo\main.lua') -Destination (Join-Path $example 'main.lua')
Copy-Item -LiteralPath (Join-Path $sourceRoot 'demo\nei_demo.cpp') -Destination (Join-Path $example 'nei_demo.cpp')

# Componentes: os assets vão no pacote; a ROM do SM64 nunca.
$components = [ordered]@{
    profile = $Profile
    version = 2
    components = @(
        [ordered]@{
            id = 'nei-assets-core'
            path = 'assets/nei-assets-core.o2r'
            bundled = $true
            source = 'tools/build-nei-assets.py, a partir de skijer/Shipwright (branch Not-Enough-Items) c29262b'
            license = 'sem licença declarada; direitos de skijer e colaboradores (NOTICE.md)'
            without = 'só a Roc''s Feather e a Roc''s Cape, com ícone e modelo provisórios'
        },
        [ordered]@{
            id = 'nei-assets-expansion.sm64, nei-assets-expansion.ssbb'
            path = 'assets/nei-assets-expansion.<nome>.o2r'
            bundled = $true
            source = 'tools/build-nei-assets.py, a partir do mesmo commit'
            license = 'sem licença declarada; direitos de skijer e colaboradores (NOTICE.md)'
            without = 'a Mario Mask e a Poké Ball ficam fora do registro'
        },
        [ordered]@{
            id = 'nei-assets-form.*, nei-assets-network.*'
            path = $null
            bundled = $false
            source = 'tools/build-nei-assets.py'
            license = 'sem licença declarada'
            without = 'sem efeito nesta versão: o código das formas e da rede não entra na DLL'
        },
        [ordered]@{
            id = 'oot.o2r, mm.o2r'
            path = $null
            bundled = $false
            source = 'arquivos do jogo do próprio usuário'
            license = 'nunca distribuídos'
            without = 'texturas que o fork copiou do jogo (pá, vara de pesca, máscara do Mario) são lidas daqui, pelo caminho do jogo; sem o mm.o2r a máscara do Mario fica sem duas texturas'
        },
        [ordered]@{
            id = 'sm64-rom'
            path = $null
            required = $false
            source = 'ROM do próprio usuário'
            license = 'nunca distribuída'
            without = 'sem efeito nesta versão (expansão Mario fica para o NEI-015)'
        }
    )
}
if ($Profile -eq 'oot') {
    $components.components = @(
        [ordered]@{ id = 'nei-assets-core'; path = 'assets/nei-assets-core.o2r'; bundled = $true },
        [ordered]@{ id = 'nei-assets-expansion.ssbb'; path = 'assets/nei-assets-expansion.ssbb.o2r'; bundled = $true },
        [ordered]@{ id = 'nei-assets-expansion.sm64'; bundled = $false;
                    without = 'Mario Mask fora do registro: depende de texturas MM' },
        [ordered]@{ id = 'oot.o2r'; bundled = $false; source = 'base do próprio usuário, conferida por SHA-256' }
    )
    $components.excluded_components = $packageManifest.excluded_components
}
Write-Utf8NoBom (Join-Path $coreStage 'docs\components.json') ($components | ConvertTo-Json -Depth 4)

$notice = @"
# Licenças

- Código do Link-Span neste pacote (cola do coremod, registro, save, Lua, header e documentação): domínio
  público pela CC0 1.0 Universal (``LICENSE``).
- Código de itens do fork Not Enough Items (``skijer/Shipwright``, branch ``Not-Enough-Items``, commit ``c29262b``), compilado na DLL: o
  fork não publica licença; esse código segue com skijer e colaboradores (``NOTICE.md``).
- Assets do mesmo fork (modelos, ícones, texturas e nomes dos itens), em ``assets/nei-assets-*.o2r``: gerados do
  commit ``c29262b`` por ``tools/build-nei-assets.py``. O fork não publica licença; os direitos seguem com skijer e
  colaboradores. O ``assets/nei-assets-manifest.json`` lista a origem e o SHA-256 de cada arquivo; a única troca é a
  textura do Spinner, material gerado para o Link-Span. Texturas do fork iguais às do jogo não vão: o modelo aponta
  para o caminho delas no ``oot.o2r`` ou no ``mm.o2r`` do jogador (``game_data`` no manifesto).
- Nenhum dado do jogo e nenhuma ROM vão neste pacote.

## nlohmann/json (compilado na DLL)

"@
if ($Profile -eq 'oot') {
    $notice = $notice.Replace('no `oot.o2r` ou no `mm.o2r` do jogador', 'nas bases OoT do jogador (perfil oot; MM excluído)')
}
Write-Utf8NoBom (Join-Path $coreStage 'docs\LICENSES.md') ($notice + (Get-Content -LiteralPath $jsonCopyright -Raw))

Add-Type -AssemblyName System.IO.Compression.FileSystem
$package = Join-Path $packageRoot "LinkSpan-NEI-$version-layout-$layout.shipmod"
New-DeterministicZip $coreStage $package
& $validatorExe $package
if ($LASTEXITCODE -ne 0) { throw "Pacote NEI inválido: $package" }

$contents = Get-ChildItem -LiteralPath $coreStage -Recurse -File | Sort-Object FullName | ForEach-Object {
    [ordered]@{
        path = $_.FullName.Substring($coreStage.Length + 1).Replace('\', '/')
        size = $_.Length
        sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    }
}
$report = [ordered]@{
    profile = $Profile
    package = [System.IO.Path]::GetFileName($package)
    size = (Get-Item -LiteralPath $package).Length
    sha256 = (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash
    layout = $layoutMatch.Groups[1].Value
    host_fingerprint = $fingerprint
    host_symbols = 'soh.symbols (instalar ao lado de soh.exe)'
    contents = @($contents)
}
Write-Utf8NoBom ([System.IO.Path]::ChangeExtension($package, '.contents.json')) ($report | ConvertTo-Json -Depth 4)

if ($Demo) {
    $demoDll = Resolve-InputFile (Join-Path $ProviderDirectory 'linkspan_nei_demo.dll') 'NEI demo DLL'
    $demoStage = Join-Path $staging 'nei-demo'
    [System.IO.Directory]::CreateDirectory((Join-Path $demoStage 'provider')) | Out-Null
    Write-Utf8NoBom (Join-Path $demoStage 'manifest.toml') $demoManifest
    Copy-Item -LiteralPath (Join-Path $sourceRoot 'demo\main.lua') -Destination (Join-Path $demoStage 'main.lua')
    Copy-Item -LiteralPath $demoDll -Destination (Join-Path $demoStage 'provider\linkspan_nei_demo.dll')
    $demoPackage = Join-Path $packageRoot "LinkSpan-NEI-Demo-$version-layout-$layout.zip"
    New-DeterministicZip $demoStage $demoPackage
    & $validatorExe $demoPackage
    if ($LASTEXITCODE -ne 0) { throw "Pacote do demo inválido: $demoPackage" }
}

$report | ConvertTo-Json -Depth 4
