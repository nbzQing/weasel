$ErrorActionPreference='Stop'
$repo=Split-Path $PSScriptRoot -Parent
$dir=Join-Path $repo "build\mode-$([guid]::NewGuid())"
$null=New-Item -ItemType Directory -Path $dir
$source=Get-Content "$repo\output\install.nsi" -Raw
$mode=[regex]::Match($source,'(?ms)^Function SelectInstallMode\r?\n.*?^FunctionEnd').Value
if (!$mode -or $source.IndexOf(' /choose') -lt 0 -or
    $source.IndexOf(' /choose') -gt $source.IndexOf('Call RemoveOldVersion')) {
  throw 'The picker must run before removing the old version'
}
# Compile only the mode selector. Quit before displaying UI or installing files.
$test=@'
Unicode true
RequestExecutionLevel user
!include FileFunc.nsh
!include LogicLib.nsh
OutFile "mode.exe"
Var SetupArgument
Var AskInstallOptions
@MODE@
Function .onInit
  Call SelectInstallMode
  StrCmp $SetupArgument "/t" 0 +3
  SetErrorLevel 13
  Quit
  StrCmp $SetupArgument "/s" 0 +3
  SetErrorLevel 12
  Quit
  StrCmp $SetupArgument "/install-quiet" 0 unexpected
  IntOp $0 10 + $AskInstallOptions
  SetErrorLevel $0
  Quit
unexpected:
  SetErrorLevel 99
  Quit
FunctionEnd
Section
SectionEnd
'@
$test.Replace('@MODE@',$mode) | Set-Content "$dir\mode.nsi" -Encoding utf8BOM
& 'C:\Program Files (x86)\NSIS\makensis.exe' /V2 "$dir\mode.nsi"
if($LASTEXITCODE){throw 'Mode test compilation failed'}
foreach ($case in @('', '/upgrade', '/S', '/T', '/s', '/S /T', '/upgrade /S', '/D=C:\test')) {
  $expected=switch -CaseSensitive ($case) {
    '/upgrade' {10}
    '/S /T' {13}
    '/T' {13}
    '/upgrade /S' {10}
    '/S' {10}
    '/s' {12}
    default {11}
  }
  $proc=[Diagnostics.ProcessStartInfo]::new("$dir\mode.exe",$case)
  $proc.UseShellExecute=$false
  $proc.WindowStyle='Hidden'
  $p=[Diagnostics.Process]::Start($proc)
  $p.WaitForExit()
  if ($p.ExitCode -ne $expected) {throw "Mode '$case' got $($p.ExitCode) expected $expected"}
  "PASS '$case' mode $expected"
}
foreach ($v in '0.18.0.7','0.18.0.8','0.18.0.9') {
  & "$PSScriptRoot\New-Appcast.ps1" -Version $v -InstallerName "weasel-official-0.18.0-custom-$v-installer.exe" -InstallerSize 42 -OutputPath "$dir\$v.xml"
  $feed=[xml](Get-Content "$dir\$v.xml" -Raw)
  $param=$feed.rss.channel.item.enclosure.GetAttribute('installerArguments','http://www.andymatuschak.org/xml-namespaces/sparkle')
  if ($param -ne $(if($v -ne '0.18.0.7'){'/upgrade'}else{''})){throw "Incorrect update arguments for $v"}
  "PASS feed $v"
}
