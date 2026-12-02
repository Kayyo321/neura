<#
.SYNOPSIS
Builds the server components that the Windows release archive links statically: OpenSSL (TLS) and nghttp2
(HTTP/2), from the sources that packaging/server-components.lock.toml pins. The Windows twin of
build-server-components.sh (B7, RULINGS-21 Q1). PostgreSQL's libpq is not built: PostgreSQL on Windows is a limit
of Neura 0.3.1.

.DESCRIPTION
Two steps, as CI runs them:

  build-server-components.ps1 -Fetch -Downloads DIR
      Downloads each pinned archive and its detached signature into DIR when it is missing or its SHA-256 differs,
      and verifies both. This is the only step that downloads.

  build-server-components.ps1 -Downloads DIR [-Jobs N] PREFIX
      Builds from the archives in DIR. It never downloads: an archive or signature that is missing, or that does
      not match the lock, stops the build. Every archive is checked against the lock's SHA-256 before it is
      unpacked, every signature against the pinned release key and signing subkey, and every licence text against
      the lock's license_sha256.

It writes:

  PREFIX\openssl     include\, lib\libssl.lib, lib\libcrypto.lib, bin\openssl.exe
  PREFIX\nghttp2     include\, lib\nghttp2.lib
  PREFIX\licenses    the two licence texts, for the archive's notices
  PREFIX\components.txt  the versions, source digests, the OpenSSL assembler build (nasm or no-asm) and the
                     compiler

Configure Neura with:
  -DNEURA_ENABLE_SERVER_TLS=ON -DOPENSSL_ROOT_DIR=PREFIX\openssl -DOPENSSL_USE_STATIC_LIBS=ON
  -DNEURA_ENABLE_SERVER_HTTP2=ON -DNEURA_NGHTTP2_ROOT=PREFIX\nghttp2
  -DNEURA_SERVER_TEST_OPENSSL=PREFIX\openssl\bin\openssl.exe -DNEURA_COMPONENT_LICENSES=PREFIX\licenses

It runs in a Visual Studio x64 developer environment (cl, link, nmake on the path, as .github/actions/windows
sets up), and needs Perl (Strawberry Perl on the windows-2022 image), GnuPG (Git for Windows ships it), tar and
CMake. OpenSSL's assembler code needs NASM. Without NASM the build falls back to no-asm, which is slower but
equivalent, and components.txt and the job summary say so (RULINGS-21: CI must say which build it got).

The libraries are static and use the static MSVC runtime (/MT), as Neura's Windows build does
(CMAKE_MSVC_RUNTIME_LIBRARY in cmake/NeuraWindows.cmake). No build machine path is compiled in: OpenSSL is
configured with a fixed prefix and installed under PREFIX through DESTDIR. Its OPENSSLDIR is the OpenSSL default on
Windows; Neura's TLS takes trust from the Windows ROOT store (src/nvm/tls_material.hpp), never from that directory.
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)] [string] $Prefix,
    [string] $Downloads,
    [ValidateRange(1, 64)] [int] $Jobs = 2,
    [switch] $Fetch
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Fail([string] $message) {
    Write-Error "build-server-components.ps1: $message" -ErrorAction Continue
    exit 1
}

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$lock = Join-Path $here 'server-components.lock.toml'
if (-not (Test-Path $lock -PathType Leaf)) { Fail "$lock is missing" }
$lockText = Get-Content -Raw -LiteralPath $lock

# The string value of KEY in [providers.SECTION].
function Lock-Value([string] $section, [string] $key) {
    $inside = $false
    foreach ($line in $lockText -split "`r?`n") {
        if ($line -eq "[providers.$section]") { $inside = $true; continue }
        if ($line -match '^\[') { $inside = $false }
        if ($inside -and $line -match "^\s*$([regex]::Escape($key))\s*=\s*`"([^`"]*)`"") { return $Matches[1] }
    }
    Fail "the lock has no $key for $section"
}

function Sha256([string] $path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant() }

function Find-Tool([string] $name, [string[]] $fallbacks) {
    $found = Get-Command $name -ErrorAction SilentlyContinue
    if ($found) { return $found.Source }
    foreach ($candidate in $fallbacks) { if (Test-Path $candidate -PathType Leaf) { return $candidate } }
    return $null
}

$gitUsr = 'C:\Program Files\Git\usr\bin'
$gpg = Find-Tool 'gpg' @("$gitUsr\gpg.exe")
if (-not $gpg) { Fail 'GnuPG (gpg) is required to verify release signatures' }
# Git for Windows' gpg is an MSYS program: it treats a path that does not start
# with '/' as relative, so C:\... becomes <cwd>/C:\... . Hand it MSYS paths
# (/c/...) through the cygpath beside it; a native gpg takes Windows paths as they are.
$cygpath = Join-Path (Split-Path -Parent $gpg) 'cygpath.exe'
function Gpg-Path([string] $path) {
    if (Test-Path $cygpath -PathType Leaf) {
        $converted = & $cygpath -u $path
        if ($LASTEXITCODE -ne 0 -or -not $converted) { Fail "cannot convert $path for gpg" }
        return $converted
    }
    return $path
}

if (-not $Downloads) {
    if (-not $Prefix) { Fail 'usage: build-server-components.ps1 [-Fetch] -Downloads DIR [-Jobs N] PREFIX' }
    $Downloads = Join-Path $Prefix 'downloads'
}
New-Item -ItemType Directory -Force -Path $Downloads | Out-Null
$Downloads = (Resolve-Path -LiteralPath $Downloads).Path

# Trusts only the pinned vendor key and signing subkey, in a keyring of its own for each verification.
function Verify-Signature([string] $section, [string] $signature, [string] $archive) {
    $primary = Lock-Value $section 'release_key'
    $signer = Lock-Value $section 'signing_subkey'
    $key = Join-Path $here "server-component-keys\$section.asc"
    if (-not (Test-Path $key -PathType Leaf)) { Fail "${section}: release key $key is missing" }
    $keyring = Join-Path ([IO.Path]::GetTempPath()) ("neura-signatures-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $keyring | Out-Null
    try {
        $gpgHome = Gpg-Path $keyring
        & $gpg --no-options --homedir $gpgHome --batch --no-autostart --quiet --import (Gpg-Path $key)
        if ($LASTEXITCODE -ne 0) { Fail "${section}: cannot import release key $key" }
        $status = & $gpg --no-options --homedir $gpgHome --batch --no-autostart --no-auto-key-retrieve `
            --trust-model always --status-fd 1 --verify (Gpg-Path $signature) (Gpg-Path $archive) 2>$null
        if ($LASTEXITCODE -ne 0) { Fail "${section}: signature verification failed for $(Split-Path -Leaf $archive)" }
        $valid = 0
        $pinned = 0
        foreach ($line in $status) {
            $fields = $line -split ' '
            if ($fields.Count -ge 12 -and $fields[0] -eq '[GNUPG:]' -and $fields[1] -eq 'VALIDSIG') {
                $valid++
                if ($fields[2] -eq $signer -and $fields[11] -eq $primary) { $pinned++ }
            }
        }
        if ($valid -ne 1 -or $pinned -ne 1) {
            Fail "${section}: signature for $(Split-Path -Leaf $archive) must match primary $primary and signing subkey $signer"
        }
        Write-Host "${section}: $(Split-Path -Leaf $archive) signature is verified (primary $primary, signing subkey $signer)"
    } finally {
        Remove-Item -Recurse -Force -LiteralPath $keyring -ErrorAction SilentlyContinue
    }
}

function Download([string] $section, [string] $url, [string] $destination) {
    Write-Host "${section}: downloading $url"
    $temporary = "$destination.partial"
    Invoke-WebRequest -Uri $url -OutFile $temporary -UseBasicParsing -MaximumRedirection 5
    Move-Item -Force -LiteralPath $temporary -Destination $destination
}

# The archive and signature of SECTION in the download directory, verified. Downloads only with -Fetch.
function Stage([string] $section) {
    $url = Lock-Value $section 'source'
    $expected = Lock-Value $section 'sha256'
    $archive = Join-Path $Downloads (Split-Path -Leaf $url)
    if (-not (Test-Path $archive -PathType Leaf) -or (Sha256 $archive) -ne $expected) {
        if (-not $Fetch) { Fail "${section}: $(Split-Path -Leaf $archive) is missing or not the locked archive; run with -Fetch first (this step never downloads)" }
        Download $section $url $archive
        $actual = Sha256 $archive
        if ($actual -ne $expected) { Remove-Item -Force -LiteralPath $archive; Fail "$url has SHA-256 $actual; the lock pins $expected" }
    }
    Write-Host "${section}: $(Split-Path -Leaf $archive) is verified (SHA-256 $expected)"
    $signatureUrl = Lock-Value $section 'signature'
    $signature = Join-Path $Downloads (Split-Path -Leaf $signatureUrl)
    if (-not (Test-Path $signature -PathType Leaf)) {
        if (-not $Fetch) { Fail "${section}: the signature $(Split-Path -Leaf $signature) is missing; run with -Fetch first" }
        Download $section $signatureUrl $signature
    }
    Verify-Signature $section $signature $archive
    return $archive
}

$opensslArchive = Stage 'openssl'
$nghttp2Archive = Stage 'nghttp2'
if ($Fetch) {
    Write-Host "The pinned archives and signatures are in $Downloads and verified."
    exit 0
}
if (-not $Prefix) { Fail 'usage: build-server-components.ps1 -Downloads DIR [-Jobs N] PREFIX' }

foreach ($tool in 'cl', 'link', 'nmake', 'perl', 'cmake') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { Fail "$tool is required (run in a Visual Studio x64 developer environment)" }
}
$tar = Find-Tool 'tar' @("$gitUsr\tar.exe")
if (-not $tar) { Fail 'tar is required' }
$nasm = Find-Tool 'nasm' @('C:\Program Files\NASM\nasm.exe')

New-Item -ItemType Directory -Force -Path $Prefix | Out-Null
$Prefix = (Resolve-Path -LiteralPath $Prefix).Path
$work = Join-Path $Prefix 'work'
foreach ($old in $work, "$Prefix\openssl", "$Prefix\nghttp2", "$Prefix\licenses", "$Prefix\components.txt") {
    if (Test-Path $old) { Remove-Item -Recurse -Force -LiteralPath $old }
}
New-Item -ItemType Directory -Path $work, "$Prefix\licenses" | Out-Null

function Run([string] $log, [scriptblock] $command) {
    & $command *> $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $log -Tail 60 | Write-Host
        Fail "a step failed; see the end of $log above"
    }
}

# Copies the licence the lock names out of the unpacked source, after checking its digest.
function Licence([string] $section, [string] $destination) {
    $path = Join-Path $work (Lock-Value $section 'license_path')
    $expected = Lock-Value $section 'license_sha256'
    if (-not (Test-Path $path -PathType Leaf)) { Fail "$path is missing" }
    $actual = Sha256 $path
    if ($actual -ne $expected) { Fail "$path has SHA-256 $actual; the lock pins $expected" }
    Copy-Item -LiteralPath $path -Destination (Join-Path "$Prefix\licenses" $destination)
}

$opensslVersion = Lock-Value 'openssl' 'version'
$nghttp2Version = Lock-Value 'nghttp2' 'version'

# OpenSSL: static libraries and the command-line tool (the TLS tests make their certificates with it), no loadable
# modules, no tests or documentation. With no-shared, OpenSSL 4.1's VC targets compile the libraries with /MT /Zl
# and the tools with /MT (Configurations/10-main.conf), which matches Neura's static runtime. The prefix is fixed so
# no build path is compiled in; the
# files are installed under PREFIX\openssl through DESTDIR, which OpenSSL's Windows makefile applies without the
# prefix's drive letter.
$asm = if ($nasm) { 'nasm' } else { 'no-asm' }
Write-Host "openssl: building $opensslVersion ($asm)"
if ($nasm) { $env:PATH = "$(Split-Path -Parent $nasm);$env:PATH" }
Run "$work\openssl-unpack.log" { & $tar -xzf $opensslArchive -C $work }
Push-Location "$work\openssl-$opensslVersion"
try {
    $configure = @('Configure', 'VC-WIN64A', '--prefix=C:\neura-openssl', '--openssldir=C:\Program Files\Common Files\SSL',
        'no-shared', 'no-module', 'no-tests', 'no-docs')
    if (-not $nasm) { $configure += 'no-asm' }
    Run "$work\openssl-configure.log" { & perl @configure }
    Run "$work\openssl-build.log" { & nmake /nologo }
    Run "$work\openssl-install.log" { & nmake /nologo install_sw "DESTDIR=$work\openssl-root" }
} finally {
    Pop-Location
}
$installed = Join-Path $work 'openssl-root\neura-openssl'
if (-not (Test-Path $installed)) { Fail "the OpenSSL install is not under $installed" }
Move-Item -LiteralPath $installed -Destination "$Prefix\openssl"
$built = ((& "$Prefix\openssl\bin\openssl.exe" version) -split ' ')[1]
if ($built -ne $opensslVersion) { Fail "the OpenSSL build reports $built, not $opensslVersion" }
Licence 'openssl' 'openssl-LICENSE.txt'

# nghttp2: the library only, static, with the static runtime. Its consumers define NGHTTP2_STATICLIB
# (cmake/windows/server-components.cmake), which the header needs to drop dllimport.
Write-Host "nghttp2: building $nghttp2Version"
Run "$work\nghttp2-unpack.log" { & $tar -xf $nghttp2Archive -C $work }
$generator = if (Get-Command ninja -ErrorAction SilentlyContinue) { 'Ninja' } else { 'NMake Makefiles' }
Run "$work\nghttp2-configure.log" {
    & cmake -S "$work\nghttp2-$nghttp2Version" -B "$work\nghttp2-build" -G $generator -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_INSTALL_PREFIX=$Prefix\nghttp2" -DCMAKE_POLICY_DEFAULT_CMP0091=NEW `
        -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DENABLE_LIB_ONLY=ON -DBUILD_SHARED_LIBS=OFF `
        -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DENABLE_DOC=OFF
}
Run "$work\nghttp2-build.log" { & cmake --build "$work\nghttp2-build" --parallel $Jobs }
Run "$work\nghttp2-install.log" { & cmake --install "$work\nghttp2-build" }
foreach ($extra in "$Prefix\nghttp2\share", "$Prefix\nghttp2\bin", "$Prefix\nghttp2\lib\pkgconfig", "$Prefix\nghttp2\lib\cmake") {
    if (Test-Path $extra) { Remove-Item -Recurse -Force -LiteralPath $extra }
}
$version = Select-String -LiteralPath "$Prefix\nghttp2\include\nghttp2\nghttp2ver.h" -Pattern "^#define NGHTTP2_VERSION `"$([regex]::Escape($nghttp2Version))`""
if (-not $version) { Fail "the nghttp2 build is not $nghttp2Version" }
Licence 'nghttp2' 'nghttp2-COPYING'

$compiler = ((& cl 2>&1) | Select-Object -First 1)
@(
    "openssl $opensslVersion $(Lock-Value 'openssl' 'sha256')",
    "openssl-assembler $asm",
    "nghttp2 $nghttp2Version $(Lock-Value 'nghttp2' 'sha256')",
    "runtime /MT",
    "cc $compiler"
) | Set-Content -LiteralPath "$Prefix\components.txt" -Encoding utf8
Remove-Item -Recurse -Force -LiteralPath $work
Get-Content -LiteralPath "$Prefix\components.txt" | Write-Host
if ($env:GITHUB_STEP_SUMMARY) {
    "Server components: OpenSSL $opensslVersion (**$asm**), nghttp2 $nghttp2Version, static runtime /MT" |
        Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY
}
