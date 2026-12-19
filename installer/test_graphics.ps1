# Run from a development checkout with game assets and a working GPU.
# The game writes settings, logs and captures only in the individual test roots.
param([string]$Client, [switch]$Duel, [switch]$Background, [switch]$Editor,
    [ValidateSet("d3d11","vulkan")][string]$NativeReplay,
    [ValidateSet("opengl","d3d11","vulkan","native","nativevk","recovery")][string[]]$Apis=@("opengl","d3d11","vulkan","recovery"),
    [ValidateRange(0,1)][double]$BackgroundPhase=0.375,
    [ValidateSet('1280x720','1920x1080','2560x1440')][string]$Size='1280x720',
    # Duel: seconds before the shot (the game's default is 9; the cut-in fires
    # at 6.5, so about 7.5 catches it on screen).
    [double]$ShotAt=0,
    # Window changes during the run, e.g. '1:1600x900;2:min;3:fs;4:fs'
    # (seconds:size; fs toggles borderless fullscreen; min minimizes for 0.7 s).
    [string]$Resize)
if (([int]$Duel.IsPresent + [int]$Background.IsPresent + [int]$Editor.IsPresent) -gt 1) { throw 'Choose only one scene switch.' }
$ErrorActionPreference = 'Stop'
if ($NativeReplay) {
    if ($Background -or $Editor) { throw 'Native replay supports the deck editor and the test duel.' }
    $Apis = @('opengl')
}
$root = Split-Path -Parent $PSScriptRoot
if (!$Client) { $Client = Join-Path $root 'bin/kaidan-client.exe' }
$exe = (Resolve-Path -LiteralPath $Client).Path
$run = Join-Path $root ('build/graphics-tests/' + [guid]::NewGuid().ToString('N'))
$envNames = 'KAIDAN_DEV_BENCH','KAIDAN_DEV_BG_ONLY','KAIDAN_DEV_BG_GP','KAIDAN_DEV_BG_PARTS','KAIDAN_DEV_BG_SEED','KAIDAN_DEV_SHOT','KAIDAN_DEV_SIZE','KAIDAN_DEV_FIRE_CUTIN','KAIDAN_DEV_MOUSE','KAIDAN_DEV_SEQ','KAIDAN_DEV_UPDATE_URL','KAIDAN_DEV_UPDATE_AUTODL','KAIDAN_DEV_NATIVE','KAIDAN_DEV_RESIZE'
# An empty string still enables presence-based developer flags. Explicitly
# remove them for the test and preserve the caller's original environment.
$envNames += 'KAIDAN_DEV_NATIVE_REPLAY'
$original = @{}
foreach ($name in $envNames) {
    $original[$name] = [Environment]::GetEnvironmentVariable($name)
    [Environment]::SetEnvironmentVariable($name, [NullString]::Value)
}
try {
    $env:KAIDAN_DEV_SIZE = $Size
    if ($Resize) { $env:KAIDAN_DEV_RESIZE = $Resize }
    if ($Background) {
        $env:KAIDAN_DEV_BG_ONLY = '1'
        $env:KAIDAN_DEV_BG_GP = $BackgroundPhase.ToString([Globalization.CultureInfo]::InvariantCulture)
    }
    foreach ($case in $Apis) {
        if ($Background -and $case -eq 'recovery') { continue }
        $dir = Join-Path $run $case
        New-Item -ItemType Directory -Path "$dir/configs","$dir/decks" -Force | Out-Null
        $links = @()
        try {
            foreach ($folder in 'assets','expansions','repositories') {
                $target = Join-Path $root $folder
                if (Test-Path -LiteralPath $target) {
                    $links += New-Item -ItemType Junction -Path "$dir/$folder" -Target $target
                }
            }
            Copy-Item -LiteralPath "$root/configs/strings.conf" -Destination "$dir/configs"
            $env:KAIDAN_DEV_SHOT = 'settings_jump|frame.bmp|jump:2'
            if ($Editor -and $case -ne 'recovery') { $env:KAIDAN_DEV_SHOT = 'editor|frame.bmp' }
            if ($Duel -and $case -ne 'recovery') {
                Copy-Item "$root/decks/*.ydk" "$dir/decks"
                Copy-Item -LiteralPath "$root/decks/.lastdeck" -Destination "$dir/decks"
                $env:KAIDAN_DEV_SHOT = if ($ShotAt -gt 0) { 'duel|frame.bmp|' + $ShotAt.ToString([Globalization.CultureInfo]::InvariantCulture) } else { 'duel|frame.bmp' }
                $env:KAIDAN_DEV_FIRE_CUTIN = 'fusion,6.5'  # Allow time for the effect before the capture on slow starts.
            }
            # d3d11 and vulkan are the native renderers, chosen in settings.conf. "native"
            # and "nativevk" force the same through KAIDAN_DEV_NATIVE (see NATIVE_RENDERER.md).
            $env:KAIDAN_DEV_NATIVE = switch ($case) { 'native' { 'd3d11' } 'nativevk' { 'vulkan' } default { $null } }
            $api = if ($case -like 'native*') { 'opengl' } else { $case }
            $pref = "graphics_api=$api"
            if ($NativeReplay) {
                $env:KAIDAN_DEV_NATIVE_REPLAY = $NativeReplay
                $nativeScene = 'deck'
                if ($Duel) {
                    $nativeScene = 'duel'
                    $env:KAIDAN_DEV_FIRE_CUTIN = $null
                    $pref += "`nbackground_mode=1`nbackground_image="
                } else {
                    Copy-Item "$root/decks/*.ydk" "$dir/decks"
                    Copy-Item -LiteralPath "$root/decks/.lastdeck" -Destination "$dir/decks"
                }
                $env:KAIDAN_DEV_SHOT = "$nativeScene|frame.bmp"
            }
            if ($Background) {
                $env:KAIDAN_DEV_SHOT = 'menu|frame.bmp'
                $pref += "`nbackground_mode=0`nbackground=main_menu"
            }
            if ($case -eq 'recovery') { $pref = "graphics_api=vulkan`ngraphics_starting=1" }
            Set-Content -LiteralPath "$dir/configs/settings.conf" -Value $pref -Encoding ascii
            $p = Start-Process -FilePath $exe -WorkingDirectory $dir -WindowStyle Hidden -PassThru
            if (!$p.WaitForExit(45000)) { $p.Kill(); $p.WaitForExit(); throw "Timed out in $dir" }
            if ($p.ExitCode -ne 0 -or !(Test-Path "$dir/frame.bmp")) { throw "Capture failed in $dir" }
            $log = Get-Content -Raw -LiteralPath "$dir/engine_log.txt"
            $settings = Get-Content -Raw -LiteralPath "$dir/configs/settings.conf"
            $marker = switch ($case) {
                { $_ -in 'd3d11','native' } { 'Native Direct3D 11' }
                { $_ -in 'vulkan','nativevk' } { 'Native Vulkan' }
                default { '.+ / \d+\.\d+' }
            }
            if ($log -notmatch "\[graphics\] $marker" -or $settings -match 'graphics_starting=1' -or
                $log -match '\[graphics\] GL error|shader failed|offscreen target .* incomplete') {
                throw "Renderer verification failed in $dir"
            }
            if ($case -eq 'recovery' -and $settings -notmatch 'graphics_api=opengl') { throw 'Recovery failed' }
            if ($Duel -and $NativeReplay -and $log -notmatch 'MSG_NEW_PHASE') {
                throw "Missing live duel in $dir"
            }
            if ($Duel -and !$NativeReplay -and $case -ne 'recovery' -and $log -notmatch '\[cutin\] board centre') {
                throw "No live cut-in rendered in $dir"
            }
            if ($Background) {
                if ($log -notmatch 'live background ready') { throw "Missing live background in $dir" }
                Write-Output "Background $case $((Get-FileHash -LiteralPath "$dir/frame.bmp").Hash)"
            }
            if ($NativeReplay) {
                if ($log -notmatch "\[native\] $NativeReplay replay passed" -or
                    !(Test-Path "$dir/native-$NativeReplay.bmp")) {
                    $failure = [regex]::Match($log, '\[native\] [^\r\n]*failed[^\r\n]*').Value
                    throw "Native replay failed in $dir. $failure"
                }
                if ($log -notmatch "\[dev\] shot $nativeScene .*\($Size\)") { throw "Unexpected drawable size in $dir" }
                Write-Output ([regex]::Match($log, '\[native\] .*changed pixels .*').Value)
                Write-Output "PASS native $NativeReplay  $dir/native-$NativeReplay.bmp"
            }
            Write-Output "PASS $case  $dir/frame.bmp"
        } finally {
            # Remove only junctions created in this unique run. Never recurse into targets.
            foreach ($link in $links) {
                if ($link.LinkType -eq 'Junction' -and $link.Parent.FullName -eq $dir) {
                    [IO.Directory]::Delete($link.FullName, $false)
                }
            }
        }
    }
} finally {
    foreach ($name in $envNames) {
        if ($null -eq $original[$name]) {
            [Environment]::SetEnvironmentVariable($name, [NullString]::Value)
        } else {
            [Environment]::SetEnvironmentVariable($name, $original[$name])
        }
    }
}
