param([switch]$VerifyOnly,[switch]$StageOnly)
$ErrorActionPreference="Stop"
$repo = Split-Path $PSScriptRoot -Parent
$work = Join-Path $repo 'build/distribution'
Set-Location -LiteralPath $work
$short = (git rev-parse --short=7 HEAD).Trim()
if ($short -notmatch '^[0-9a-f]{7,40}$') { throw 'Missing git revision' }
$version="official-0.18.0-custom-0.18.0.9.$short"
$name="weasel-$version-installer.exe"
$base=Join-Path $work 'original'
$dest=Join-Path $work 'stage\output'
$verify=Join-Path $work ("verify-"+[DateTime]::Now.ToString('yyyyMMddHHmmss'))
if((Get-FileHash .\official.exe).Hash -ne 'F2EEBDC008DF4516A3392FB581885974A1AF4A66AEF8609BBDC9F7910B9943A8'){throw "Upstream package mismatch"}
New-Item -ItemType Directory -Path "$dest\Win32","$dest\archives","$work\stage\resource" -Force | Out-Null
Copy-Item -LiteralPath $repo\resource\weasel.ico -Destination .\stage\resource
Copy-Item -LiteralPath "$base\data" -Destination $dest -Recurse -Force
Copy-Item -LiteralPath $repo\resource\status-icons -Destination .\stage\resource -Recurse -Force
# The stock archive lists quick5 without shipping the schema or dictionaries.
# Filter only the broken shared default entry, never a user's custom list.
if(!(Test-Path "$dest\data\quick5.schema.yaml")){
  $defaults=[IO.File]::ReadAllText("$base\data\default.yaml")
  $defaults=$defaults -replace '(?m)^[ \t]*-[ \t]+schema:[ \t]+quick5[ \t]*\r?\n',''
  [IO.File]::WriteAllText("$dest\data\default.yaml",$defaults,[Text.UTF8Encoding]::new($false))
}
$icons=@(Get-ChildItem $repo\resource\status-icons -File -Filter '*.ico')
$changed=@{
'WeaselSetup.exe'='WeaselSetup.exe'
'WeaselSettings.exe'='WeaselSettings.exe'
'WeaselSettings_1.exe'='Win32\WeaselSettings.exe'

'weasel.dll'='weasel.dll'
'weaselx64.dll'='weaselx64.dll'
'WeaselServer.exe'='WeaselServer.exe'
'WeaselDeployer.exe'='WeaselDeployer.exe'
'WeaselServer_1.exe'='Win32\WeaselServer.exe'
'WeaselDeployer_1.exe'='Win32\WeaselDeployer.exe'
}
foreach($file in Get-ChildItem $base -File) {
  # NSIS creates its own uninstaller. Newer 7-Zip versions also extract it.
  if ($file.Name -eq 'uninstall.exe') {continue}
  $rel=$file.Name
  if($changed.ContainsKey($rel)){
    $src=Join-Path "$repo\output" $changed[$rel]
    $out=$changed[$rel]
  }else{
    $src=$file.FullName
    $out=if($rel -like '*_1.dll'){'Win32\'+$rel.Replace('_1.dll','.dll')}else{$rel}
  }
  Copy-Item -LiteralPath $src -Destination "$dest\$out" -Force
}
foreach($item in 'WeaselSettings.exe','Win32\WeaselSettings.exe'){
  Copy-Item -LiteralPath "$repo\output\$item" -Destination "$dest\$item" -Force
}
$nsis=[IO.File]::ReadAllText("$repo\output\install.nsi")
$zip=Join-Path $work 'rime-wanxiang-base.zip'
$r=Get-Content "$repo\data\packages\wanxiang-base.json" -Raw|ConvertFrom-Json
if($r.version -ne '18.4.2' -or $r.source_digest -ne "sha256:$((Get-FileHash $zip).Hash)"){throw 'Base version or SHA-256 mismatch'}
$bundle="$dest\data\packages\wanxiang-base"
$custom="$repo\output\optional-profile"
$opt="$dest\optional-profile"
# Only reviewed defaults can be bundled. Do not use a live profile as a source.
$reviewed=@{
  'direct_emoji.dict.yaml'='1823771fe7952f8f5309886fa026c339984847ca58d3d682d853b7fa8564ff53'
  'direct_emoji.schema.yaml'='d286f2082584a879c66a25ff004ece0b3a7c94ea8d6fa085701b788e2ab3523b'
  'lua\direct_emoji.lua'='1b050d956ce6992593d05e53860f923d0005dabd8adf32fa56f2201f23b2d089'
  'my_dicts\other_emoji.dict.yaml'='fc1c9ec765b1f4fc56026e5dfd001b7ae4ebab0888510bad576e938b969d3640'
  'personal.dict.yaml'='38e925519978f64de5ddc3a825596715ed1e5695de05554cae4244a45fd64a9a'
  'wanxiang.custom.yaml'='2fa990f1d2ba1b608ed8d3e01f3337d12eea71c839b3dbfdadfae6a2898896a7'
  'wanxiang_custom.dict.yaml'='b62f2a357de61969d628a8c32d34b8db2050d94539832ed06567e8341c6b7243'
  'wanxiang_phrase.custom.yaml'='9ae28f064dabdf8517c9c7f617a5126c0763c09b9bdb8a09d929216a13d00100'
  'wanxiang_reverse.custom.yaml'='a2059125e32dab17ebe6876cfaa74aec07c380faeddaa5d898e44dd802a8fae9'
  'weasel.custom.yaml'='bf583f789da88c04623d3b4ff3c3b2f58583508f9ecf063f37da1487c36a6b93'
}
$inputs=@($reviewed.Keys)
$null=New-Item -ItemType Directory -Force "$opt\my_dicts","$opt\lua",$bundle
foreach($rel in $inputs){
  if((Get-FileHash -LiteralPath "$custom\$rel").Hash -ne $reviewed[$rel]){throw "Unreviewed preset $rel"}
  Copy-Item -LiteralPath "$custom\$rel" -Destination "$opt\$rel" -Force
}
if(@(Get-ChildItem $opt -File -Recurse -Force).Count -ne $inputs.Count){throw "unexpected profile files"}
$baseFiles=Get-Content "$repo\data\packages\wanxiang-base.files"
if ($baseFiles.Count -ne 85){throw 'Unexpected fallback package'}
Copy-Item "$repo\data\licenses\CC-BY-4.0.txt" $bundle
Copy-Item "$repo\data\packages\wanxiang-base.json" "$bundle\package.json"
$archive=[IO.Compression.ZipFile]::OpenRead($zip)
try{
  foreach($rel in $baseFiles){
    if ($rel.Contains('..') -or [IO.Path]::IsPathRooted($rel)) {throw "Invalid Base path $rel"}
    $target=Join-Path $bundle $rel
    $null=New-Item -ItemType Directory -Path (Split-Path $target -Parent) -Force
    $entry=$archive.GetEntry($rel)
    if (!$entry){throw "Missing $rel"}
    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$target,$true)
  }
}finally{$archive.Dispose()}
if((Get-Content "$bundle\version.txt" -Raw).Trim() -ne '18.4.2'){throw 'unexpected schema version'}
foreach ($path in "$bundle\wanxiang.schema.yaml","$opt\wanxiang.custom.yaml"){
 if((Get-Content $path -Raw) -notmatch '(?m)^\s*-\s*wanxiang_algebra:/base/全拼\s*(?:#.*)?$'){throw "pinyin missing $path"}
}
[IO.File]::WriteAllText("$bundle\default.custom.yaml","patch:\n  schema_list:\n    - schema: wanxiang\n".Replace('\n',"`n"),[Text.UTF8Encoding]::new($false))
$seed=@(Get-ChildItem $bundle -File -Recurse)
if($seed.Count -ne 88){throw 'unexpected Base file count'}
$cleanup=foreach($file in $seed){
  '  Delete "$INSTDIR\'+[IO.Path]::GetRelativePath($dest,$file.FullName)+'"'
}
$cleanup+=foreach($dir in (Get-ChildItem $bundle -Directory -Recurse|Sort-Object -Property FullName -Descending)){
  '  RMDir "$INSTDIR\'+[IO.Path]::GetRelativePath($dest,$dir.FullName)+'"'
}
$cleanup+='  RMDir "$INSTDIR\data\packages\wanxiang-base"'
$cleanup+='  RMDir "$INSTDIR\data\packages"'
$cleanup | Set-Content "$dest\uninstall-base.nsh" -Encoding utf8BOM
if($StageOnly){'Base and presets staged';return}
[IO.File]::WriteAllText("$dest\install.nsi",$nsis,[Text.UTF8Encoding]::new($true))
if(!$VerifyOnly){
$nsisArgs=@("/O$work\package.log", "/DWEASEL_VERSION=0.18.0","/DWEASEL_BUILD=9","/DPRODUCT_VERSION=$version","$dest\install.nsi")
$compiler=Start-Process -FilePath 'C:\Program Files (x86)\NSIS\makensis.exe' -ArgumentList $nsisArgs -Wait -PassThru -WindowStyle Hidden
if($compiler.ExitCode -ne 0){Get-Content package.log -Tail 12; throw "NSIS error"}
}
$exe=Join-Path "$dest\archives" $name
& 'C:\Program Files\7-Zip\7z.exe' x -aou "-o$verify" $exe | Select-Object -Last 6
if($LASTEXITCODE -ne 0){throw "archive error"}
$files=@(Get-ChildItem $base -Recurse -File | Where-Object FullName -NotLike '*\$PLUGINSDIR\*')
$got=@(Get-ChildItem $verify -Recurse -File | Where-Object FullName -NotLike '*\$PLUGINSDIR\*')
$picker=Join-Path $verify '$PLUGINSDIR\ChooseOptions.exe'
if ((Get-FileHash -LiteralPath $picker).Hash -ne (Get-FileHash -LiteralPath "$repo\output\WeaselSetup.exe").Hash) {
  throw 'The pre-install folder picker does not match the rebuilt setup program'
}
foreach($file in $seed){
  $rel=[IO.Path]::GetRelativePath($dest,$file.FullName)
  if((Get-FileHash -LiteralPath $file.FullName).Hash -ne (Get-FileHash -LiteralPath "$verify\$rel").Hash){throw "Base hash mismatch $rel"}
}
foreach($rel in $inputs){
  $path=Join-Path $verify ('$PLUGINSDIR\optional-profile\'+$rel)
  if((Get-FileHash -LiteralPath "$custom\$rel").Hash -ne (Get-FileHash -LiteralPath $path).Hash){throw "preset mismatch $rel"}
}
if(@(Get-ChildItem -LiteralPath (Join-Path $verify '$PLUGINSDIR\optional-profile') -Recurse -Force -File).Count -ne $inputs.Count){throw "unexpected presets"}
"Verified $($seed.Count) Base and setup files + $($inputs.Count) optional files"
if(($files.Count + 2 + $icons.Count + $seed.Count) -ne $got.Count){throw "payload count mismatch $($files.Count) $($got.Count)"}
foreach($icon in $icons){
  if((Get-FileHash -LiteralPath $icon.FullName).Hash -ne (Get-FileHash -LiteralPath "$verify\icons\status\$($icon.Name)").Hash){throw "icon mismatch"}
}
foreach($file in $files){
  $rel=$file.FullName.Substring($base.Length+1)
  if ($rel -eq 'uninstall.exe') {
    # This entry is generated from the current uninstall section, not copied
    # from the official installer. Require a distinct, nonempty output.
    $generated=Get-Item -LiteralPath "$verify\uninstall.exe" -ErrorAction Stop
    if ($generated.Length -le 0 -or
        (Get-FileHash -LiteralPath $generated.FullName).Hash -eq (Get-FileHash -LiteralPath $file.FullName).Hash) {
      throw 'Missing or unchanged NSIS uninstaller'
    }
    continue
  }
  $expected=if($rel -eq 'data\default.yaml'){"$dest\data\default.yaml"}elseif($changed.ContainsKey($rel)){Join-Path "$repo\output" $changed[$rel]}else{$file.FullName}
  if((Get-FileHash -LiteralPath $expected).Hash -ne (Get-FileHash -LiteralPath "$verify\$rel").Hash){throw "mismatch $rel"}
}
"Payload verified $($got.Count) files including $($changed.Count) rebuilt binaries."
foreach($rel in $changed.Keys) {
  if((Get-FileHash -LiteralPath "$repo\output\$($changed[$rel])").Hash -ne (Get-FileHash -LiteralPath "$verify\$rel").Hash){throw "binary mismatch $rel"}
  $pe=[IO.File]::ReadAllBytes("$verify\$rel")
  if((Get-Item "$verify\$rel").VersionInfo.ProductVersionRaw.ToString() -ne '0.18.0.9'){throw "old binary $rel"}
  $machine=[BitConverter]::ToUInt16($pe,[BitConverter]::ToInt32($pe,60)+4)
  $target=if($changed[$rel] -like 'Win32\*' -or $rel -in 'weasel.dll','WeaselSetup.exe'){332}else{34404}
  if($machine -ne $target){throw "bad architecture $rel"}
  "$rel machine $($machine.ToString('x'))"
}
if((Get-Item $exe).VersionInfo.ProductVersionRaw.ToString() -ne '0.18.0.9'){throw "unexpected installer version"}
$output=Join-Path $repo 'output\archives'
Copy-Item -LiteralPath $exe -Destination "$output\$name" -Force
$hash=(Get-FileHash -LiteralPath $exe).Hash.ToLowerInvariant()
"$hash  $name" | Set-Content "$output\SHA256SUMS.txt" -Encoding ascii
& "$repo\tools\New-Appcast.ps1" -Version '0.18.0.9' -InstallerName $name -InstallerSize (Get-Item $exe).Length
