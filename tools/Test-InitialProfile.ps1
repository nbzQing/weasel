param([string]$Arch='x64',[string[]]$Cases=@('fresh','accept','skip','existing','upgrade','retained','race'))
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$root=Join-Path $PWD "build\test-$Arch-$([guid]::NewGuid())"
$null=New-Item -ItemType Directory -Path $root
$d=Join-Path $PWD 'build\distribution\stage\output'
$p=if($Arch -eq 'x64'){$d}else{"$d\Win32"}
$lib=if($Arch -eq 'x64'){'lib64'}else{'lib'}
& cl.exe /nologo /EHsc /std:c++17 /MT /utf-8 /Iinclude tools/ProfileCandidates.cpp "/Fo:$root\probe.obj" "/Fe:$root\probe.exe" /link "$lib\rime.lib"
if ($LASTEXITCODE) { throw 'Failed to build typing probe' }
Copy-Item -LiteralPath "$p\WeaselSettings.exe","$p\rime.dll" -Destination $root
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class PresetTest {
public delegate bool Proc(IntPtr w,IntPtr l);
[DllImport("user32.dll")]public static extern bool EnumWindows(Proc p,IntPtr l);
[DllImport("user32.dll")]public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
[DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h,StringBuilder b,int n);
public static IntPtr Offer(uint id){
 IntPtr result=IntPtr.Zero;
 EnumWindows(delegate(IntPtr h,IntPtr l){uint pid;GetWindowThreadProcessId(h,out pid);if(id==pid){var b=new StringBuilder(80);GetWindowText(h,b,80);if(b.ToString()=="复制预设文件" || b.ToString()=="Copy preset files")result=h;}return true;},IntPtr.Zero);
 return result;
}

[DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr hwnd,int id);
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int msg,IntPtr w,IntPtr l);
}
"@
$env:WEASEL_SETTINGS_PREVIEW='1'
$env:WEASEL_PREVIEW_SHARED_DIR="$d\data"
$presets=@(Get-ChildItem "$d\optional-profile" -Recurse -File)
foreach($case in $Cases){
  $u="$root\$case"
  $null=New-Item -ItemType Directory -Path $u
  $env:WEASEL_PREVIEW_USER_DIR=$u
  $args4='/install-custom-profile "'+$d+'\optional-profile" 0'
  if($case -eq 'fresh'){$args4='/install'}
  if($case -eq 'upgrade'){$args4='/install-preserve'}
  if($case -eq 'existing'){
    $null=New-Item -ItemType Directory "$u\my_dicts","$u\lua"
    foreach ($file in $presets){
      $rel=[IO.Path]::GetRelativePath("$d\optional-profile",$file.FullName)
      "# user's config $rel`npatch: {}"|Set-Content "$u\$rel"
    }
    "patch:`n  schema_list:`n    - schema: luna_pinyin`n  menu/page_size: 8" | Set-Content "$u\default.custom.yaml"
    "schema:`n  schema_id: wanxiang`n  name: original"| Set-Content "$u\wanxiang.schema.yaml"
    "keep-version" | Set-Content "$u\version.txt"
  }
  if ($case -eq 'retained'){"# retained settings`npatch: {}" |Set-Content "$u\weasel.custom.yaml"}
  $before=@(Get-ChildItem $u -File -Recurse|Get-FileHash)
  $process=Start-Process -FilePath "$root\WeaselSettings.exe" -ArgumentList $args4 -PassThru -WorkingDirectory $root -WindowStyle Hidden
  $offered=$false
  try{
    $watch=[Diagnostics.Stopwatch]::StartNew()
    while(!$process.HasExited -and $watch.Elapsed.TotalSeconds -lt 85){
      Start-Sleep -Milliseconds 180
      $process.Refresh()
      if($process.HasExited){break}
      $h=[PresetTest]::Offer($process.Id)
      if($h -ne [IntPtr]::Zero -and !$offered){
        if($case -notin 'accept','skip','race'){throw "Unexpected preset prompt $case"}
        if($case -eq 'race'){'# race'|Set-Content "$u\weasel.custom.yaml"}
        $offered=$true
        $id=if($case -eq 'skip'){2}else{6}
        if(![PresetTest]::PostMessage($h,1126,[IntPtr]$id,[IntPtr]::Zero)){throw 'Could not select'}
      }
    }
    if(!$process.HasExited){throw "timed out $case"}
    if($process.ExitCode){throw "Deployment failed $case $($process.ExitCode)"}
  }finally{if(!$process.HasExited){$process.Kill()}}
  if($offered -ne ($case -in 'accept','skip','race')){throw "offer mismatch $case"}
  foreach ($hash in $before){if((Get-FileHash -LiteralPath $hash.Path).Hash -ne $hash.Hash){throw "overwritten $($hash.Path)"}}
  $added=0
  foreach ($file in $presets){
    $rel=[IO.Path]::GetRelativePath("$d\optional-profile",$file.FullName)
    if((Test-Path -LiteralPath "$u\$rel") -and (Get-FileHash -LiteralPath "$u\$rel").Hash -eq (Get-FileHash $file.FullName).Hash){$added++}
  }
  if($added -ne $(if($case -eq 'accept'){10}else{0})){throw "$case added $added"}
  if($case -in 'fresh','accept','skip'){
    if((Get-Content "$u\version.txt" -Raw).Trim() -ne '18.4.2'){throw "Base version"}
    if((Get-Content "$u\build\default.yaml" -Raw) -notmatch 'schema: wanxiang'){throw 'No Base enabled'}
    $symbols=$case -eq 'accept'
    if((Test-Path "$u\build\direct_emoji.table.bin") -ne $symbols){throw 'Unexpected symbol index state'}
    & "$root\probe.exe" "$d\data" $u $case
    if($LASTEXITCODE){throw "Failed nihao $LASTEXITCODE"}
  }else{
    if(Test-Path "$u\wanxiang.dict.yaml"){throw 'Unexpected Base install'}
    if($case -eq 'race' -and (Get-Content "$u\weasel.custom.yaml" -Raw).Trim() -ne '# race'){throw 'overwrote late file'}
  }
  "PASS $case offered=$offered copied=$added protected=$($before.Count)"
}
