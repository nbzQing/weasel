param(
  [ValidateSet('msbuild','xmake')][string]$Variant='xmake',
  [switch]$Offline
)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$repo=$PWD.Path
$work=Join-Path $repo 'build/distribution'
$null=New-Item -ItemType Directory -Force $work
if (!(Test-Path "$env:BOOST_ROOT\boost\version.hpp")) { throw 'Set BOOST_ROOT to Boost 1.84.0' }

function Get-VerifiedArchive($url,$name,$sha256,$dir) {
  $file=Join-Path $work $name
  if (!(Test-Path -LiteralPath $file)) {
    if ($Offline) {throw "Missing $file"}
    Invoke-WebRequest $url -OutFile $file -MaximumRetryCount 3 -RetryIntervalSec 4
  }
  if ((Get-FileHash -LiteralPath $file).Hash -ne $sha256) {throw "Digest mismatch for $name"}
  if ($dir) {
    if (Test-Path "$work\$dir") {throw "Use a clean build directory for $dir"}
    & 7z.exe x $file -aou "-o$work\$dir" -bso0
    if ($LASTEXITCODE) {throw "Cannot extract $name"}
  }
}
$upstream='https://github.com/rime/weasel/releases/download/0.18.0/weasel-0.18.0.0-installer.exe'
Get-VerifiedArchive $upstream 'official.exe' 'f2eebdc008df4516a3392fb581885974a1af4a66aef8609bbdc9f7910b9943a8' 'original'
$base=Get-Content data/packages/wanxiang-base.json -Raw|ConvertFrom-Json
Get-VerifiedArchive $base.source_url 'rime-wanxiang-base.zip' ($base.source_digest -replace '^sha256:','') ''
$libs=@{
  x64='a10f0adabbe4aff889ce9555f9ebea9857d2ce565e25246efe9c9d878d3cbad7'
  x86='ca1d010cad49205b31f0c13e0357f458cfd98cca47a65a65345a356c66009e0f'
}
foreach ($arch in 'x64','x86'){
  $name="rime-1.18.0-Windows-msvc-$arch.7z"
  Get-VerifiedArchive "https://github.com/rime/librime/releases/download/1.18.0/$name" $name $libs[$arch] $arch
  $dir=if($arch -eq 'x64'){'lib64'}else{'lib'}
  Copy-Item "$work\$arch\dist\lib\rime.lib" $dir -Force
}
Copy-Item "$work\x86\dist\include\rime_*.h" include -Force
$env:VERSION_MAJOR='0'
$env:VERSION_MINOR='18'
$env:VERSION_PATCH='0'
$env:VERSION_BUILD='8'
$env:FILE_VERSION='0.18.0.8'
$env:PRODUCT_VERSION=$env:FILE_VERSION
if (!$env:SDKVER){$env:SDKVER='10.0.22621.0'}
if ($Variant -eq 'msbuild'){
  $env:PLATFORM_TOOLSET='v143'
  $props=Get-Content weasel.props.template -Raw
  foreach($key in 'BOOST_ROOT','PLATFORM_TOOLSET','VERSION_MAJOR','VERSION_MINOR','VERSION_PATCH','FILE_VERSION','PRODUCT_VERSION') {
    $props=$props.Replace(('$'+$key),[Environment]::GetEnvironmentVariable($key))
  }
  $props.Replace('VERSION_MAJOR=$(VERSION_MAJOR);','VERSION_BUILD=8;VERSION_MAJOR=$(VERSION_MAJOR);') | Set-Content weasel.props -Encoding utf8
  foreach($platform in 'x64','Win32') {
    & msbuild.exe weasel.sln '/t:WeaselServer;WeaselTSF;WeaselDeployer' /p:Configuration=Release "/p:Platform=$platform" "/p:WindowsTargetPlatformVersion=$env:SDKVER" /m:3
    if ($LASTEXITCODE){throw "MSBuild failed for $platform"}
  }
}
# WeaselSettings has its own xmake target, separate from the official deployer.
$targets=@('WeaselSettings')
if ($Variant -eq 'xmake'){$targets+='WeaselServer','WeaselTSF','WeaselDeployer'}
foreach($arch in 'x64','x86'){
  & xmake f -P $repo -p windows -a $arch -m release --ccache=n -c "--vs_sdkver=$env:SDKVER" -y
  if($LASTEXITCODE){throw 'xmake configuration failed'}
  $archTargets=$targets
  if ($arch -eq 'x86') { $archTargets+='WeaselSetup' }
  foreach($target in $archTargets) {
    & xmake b -P $repo -j 4 $target
    if($LASTEXITCODE){throw "Failed $target for $arch"}
  }
}
& "$PSScriptRoot\Package-Distribution.ps1"
