[CmdletBinding()]
param([switch]$PrepareOnly)
$ErrorActionPreference='Stop'
$project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$install=(Resolve-Path 'E:/SteamLibrary/steamapps/common/PBZ').Path
$acf=Get-Content -Raw -LiteralPath 'E:/SteamLibrary/steamapps/appmanifest_4115450.acf'
$build=[regex]::Match($acf,'"buildid"\s+"(\d+)"').Groups[1].Value
if(!$build){throw 'Cannot identify the installed Steam build'}
$base=Join-Path $project "Saved/PBZLadderCapture/build-$build"
$game=Join-Path $base 'game'
$bin=Join-Path $game 'platform/steam'
$loader=Join-Path $bin 'ue4ss'
$package=Join-Path $project 'Saved/PBZTraceWork/UE4SSPreflight-26367565/package'
$control=Join-Path $base 'control'
$utf8=[Text.UTF8Encoding]::new($false)
function Write-Utf8($path,$content){[IO.File]::WriteAllText($path,$content,$utf8)}
function Copy-Once($src,$dst){if(!(Test-Path -LiteralPath $dst)){Copy-Item -LiteralPath $src -Destination $dst -Recurse}}
function Hash($path){(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}
if(Get-Process PBZ -ErrorAction SilentlyContinue){throw 'A PBZ session is running. Save and exit normally before staging or launching a second copy.'}
foreach($dir in @($bin,$loader,$control,(Join-Path $base 'runs'),(Join-Path $game 'ProjectPBZ/Saved'),(Join-Path $loader 'Mods'))){[IO.Directory]::CreateDirectory($dir)|Out-Null}
foreach($name in 'Engine','ProjectPBZ/Content','ProjectPBZ/Plugins'){
    $dst=Join-Path $game $name
    $src=(Resolve-Path (Join-Path $install $name)).Path
    if(!(Test-Path -LiteralPath $dst)){New-Item -ItemType Junction -Path $dst -Target $src |Out-Null}
    $link=Get-Item -LiteralPath $dst
    if($link.LinkType -ne 'Junction' -or [IO.Path]::GetFullPath(@($link.Target)[0]) -ne $src){throw "Unexpected asset link: $dst"}
}
foreach($name in 'steam_api64.dll','steam_appid.txt','ProjectPBZ/Binaries','ProjectPBZ/SteamInput','ProjectPBZ/PBZInstallManifest.bin','ProjectPBZ/Saved/SaveGames'){
    $src=Join-Path $install $name
    if(Test-Path -LiteralPath $src){Copy-Once $src (Join-Path $game $name)}
}
Get-ChildItem -LiteralPath (Join-Path $install 'platform/steam') |ForEach-Object {Copy-Once $_.FullName (Join-Path $bin $_.Name)}
Copy-Once (Join-Path $package 'dwmapi.dll') (Join-Path $bin 'dwmapi.dll')
Get-ChildItem -LiteralPath (Join-Path $package 'ue4ss') |Where-Object Name -ne 'Mods'|ForEach-Object {Copy-Once $_.FullName (Join-Path $loader $_.Name)}
Copy-Once (Join-Path $package 'ue4ss/Mods/shared') (Join-Path $loader 'Mods/shared')
$settings=Join-Path $loader 'UE4SS-settings.ini'
Write-Utf8 $settings ([regex]::Replace([IO.File]::ReadAllText($settings),'(?m)^EnableDumping\s*=\s*1','EnableDumping = 0'))
$mod=Join-Path $loader 'Mods/PBZLadderCapture/Scripts'
[IO.Directory]::CreateDirectory($mod)|Out-Null
$exe=Join-Path $bin 'PBZ.exe'
$hash=Hash $exe
if($hash -ne (Hash (Join-Path $install 'platform/steam/PBZ.exe'))){throw 'Staged executable differs from installed build'}
if((Hash (Join-Path $loader 'UE4SS.dll')) -ne (Hash (Join-Path $package 'ue4ss/UE4SS.dll'))){throw 'Staged loader differs from source package'}
$manifest=[ordered]@{steam_build=$build;executable=$exe;exe_sha256=$hash;ue4ss_sha256=(Hash (Join-Path $loader 'UE4SS.dll'));platform='Windows x64';collector='PBZLadderCapture';observation='game-thread reflected API';source_game=$install}
Write-Utf8 (Join-Path $base 'build.json') ($manifest|ConvertTo-Json)
Write-Utf8 (Join-Path $loader 'Mods/mods.txt') "PBZLadderCapture : 1`n"
if($PrepareOnly){Write-Output "Staged $exe";return}
foreach($name in 'animation.lua','observer.lua'){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $mod $name) -Force}
$boot='return assert(loadfile([['+$mod.Replace('\','/')+'/observer.lua]]))([['+$base.Replace('\','/')+']],[['+$mod.Replace('\','/')+']])'
Write-Utf8 (Join-Path $mod 'main.lua') $boot
$manifest['scripts_sha256']=@{observer=(Hash (Join-Path $mod 'observer.lua'));animation=(Hash (Join-Path $mod 'animation.lua'))}
Write-Utf8 (Join-Path $base 'build.json') ($manifest|ConvertTo-Json)
$basedir=(Join-Path $game 'ProjectPBZ/Binaries/Win64')
$profile=(Join-Path $base 'user-profile')
$diagnosticStamp=Get-Date -Format yyyyMMdd-HHmmss-fff
$proc=Start-Process -RedirectStandardOutput (Join-Path $base "startup-$diagnosticStamp.log") -RedirectStandardError (Join-Path $base "stderr-$diagnosticStamp.log") -PassThru -FilePath $exe -WorkingDirectory $game -WindowStyle Normal -ArgumentList @('ProjectPBZ',("-basedir=`"$basedir`""),("-UserDir=`"$profile`""),'-pc-platform=Steam','-windowed','-ResX=1600','-ResY=900','-nosplash','-stdout','-FullStdOutLogOutput','-FORCELOGFLUSH','-LogTimes')
Write-Output "Launched PBZ PID $($proc.Id), observer awaiting handshake. $control"




