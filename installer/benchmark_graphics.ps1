# Run from a development checkout with game assets and a working GPU.
# The game writes settings, logs and captures only in the individual test roots.
param(
    [string]$Client,
    [switch]$NvidiaTelemetry,
    [switch]$NoVsync,
    # Static backdrop instead of the live one (to separate its GPU cost).
    [switch]$PlainBackground,
    [string]$CutinCapture,
    [ValidateSet("fusion","ritual","xyz","synchro","link","all")][string]$Effect="fusion",
    [ValidateSet(30,45,60,72,90,120,144)][int]$FrameCap=120,
    [ValidateSet("Efficient","Balanced","Precise")][string]$Pacing="Balanced",
    [ValidateRange(10,120)][int]$Seconds=12,
    [ValidateSet("menu","deck","duel","fx","video","settings_jump")][string[]]$Scenes=@("duel","menu","deck"),
    [ValidateSet("opengl","d3d11","vulkan","native","nativevk")][string[]]$Apis=@("d3d11","vulkan","opengl")
)
$ErrorActionPreference = 'Stop'
if ($Effect -eq 'all' -and $Seconds -lt 24) { $Seconds = 24 }
if ($CutinCapture -and ($Scenes.Count -ne 1 -or $Scenes[0] -ne 'menu')) {
    throw 'Cut-in captures require the menu scene.'
}
$root = Split-Path -Parent $PSScriptRoot
if (!$Client) { $Client = Join-Path $root 'bin/kaidan-client.exe' }
$exe = (Resolve-Path -LiteralPath $Client).Path
$run = Join-Path $root ('build/benchmarks/' + [guid]::NewGuid().ToString('N'))
$envNames = 'KAIDAN_DEV_BG_ONLY','KAIDAN_DEV_BG_GP','KAIDAN_DEV_BG_PARTS','KAIDAN_DEV_BG_SEED','KAIDAN_DEV_SHOT','KAIDAN_DEV_SIZE','KAIDAN_DEV_BENCH','KAIDAN_DEV_FIRE_CUTIN','KAIDAN_DEV_MOUSE','KAIDAN_DEV_SEQ','KAIDAN_DEV_UPDATE_URL','KAIDAN_DEV_UPDATE_AUTODL','KAIDAN_DEV_NATIVE'
if ($CutinCapture) { $envNames += 'KAIDAN_DEV_CUTIN' }
if ($NvidiaTelemetry) {
    $monitorExe = (Get-Command nvidia-smi.exe -CommandType Application -ErrorAction Stop).Source
}
# An empty string still enables presence-based developer flags. Explicitly
# remove them for the test and preserve the caller's original environment.
$original = @{}
foreach ($name in $envNames) {
    $original[$name] = [Environment]::GetEnvironmentVariable($name)
    [Environment]::SetEnvironmentVariable($name, [NullString]::Value)
}
try {
    if ($CutinCapture) { $env:KAIDAN_DEV_CUTIN = $CutinCapture }
    $env:KAIDAN_DEV_BENCH="$Seconds"
    $results = @()
    foreach ($scene in $Scenes) {
        foreach ($case in $Apis) {
            $env:KAIDAN_DEV_FIRE_CUTIN = if ($scene -eq "fx") { "$Effect,7" } else { $null }
            # d3d11 and vulkan are the native renderers, chosen in settings.conf. "native"
            # and "nativevk" force the same through KAIDAN_DEV_NATIVE (see NATIVE_RENDERER.md).
            $env:KAIDAN_DEV_NATIVE = switch ($case) { "native" { "d3d11" } "nativevk" { "vulkan" } default { $null } }
            $dir = Join-Path $run "$scene-$case"
            New-Item -ItemType Directory -Path "$dir/configs","$dir/decks" -Force | Out-Null
            $links = @()
            $monitor = $null
            try {
                $folders = @('assets','expansions','repositories')
                if ($scene -eq "video") {
                    # Use an isolated name to exercise FFmpeg instead of the live main_menu shader.
                    New-Item -ItemType Directory -Path "$dir/assets/background" | Out-Null
                    Copy-Item -LiteralPath "$root/assets/background/main_menu_720p30.webm" -Destination "$dir/assets/background/bench_clip.webm"
                    $folders = @('expansions','repositories')
                    foreach ($item in Get-ChildItem -LiteralPath "$root/assets" -Directory) {
                        if ($item.Name -ne "background") { $folders += "assets/$($item.Name)" }
                    }
                }
                foreach ($folder in $folders) {
                    $target = Join-Path $root $folder
                    if (Test-Path -LiteralPath $target) {
                        $links += New-Item -ItemType Junction -Path "$dir/$folder" -Target $target
                    }
                }
                Copy-Item -LiteralPath "$root/configs/strings.conf" -Destination "$dir/configs"
                $env:KAIDAN_DEV_SHOT = "$scene|frame.bmp"
                Copy-Item "$root/decks/*.ydk" "$dir/decks"
                Copy-Item -LiteralPath "$root/decks/.lastdeck" -Destination "$dir/decks"
                $api = if ($case -like 'native*') { 'opengl' } else { $case }
                $pref = @("graphics_api=$api","resolution=4","fps_cap=$FrameCap","menu_fps_cap=$FrameCap","vsync=1","duel_view=1","ui_scale=1","background_mode=0","background=main_menu")
                if ($NoVsync) { $pref = $pref -replace '^vsync=1$', 'vsync=0' }
                if ($PlainBackground) { $pref = ($pref -replace '^background_mode=0$', 'background_mode=1') + 'background_image=' }
                if ($scene -eq "video") { $pref = $pref -replace "^background=main_menu$", "background=bench_clip" }
                $mode = [array]::IndexOf(@("efficient","balanced","precise"), $Pacing.ToLowerInvariant())
                $pref += "frame_pacing=$mode"
                if ($scene -eq "settings_jump") { $env:KAIDAN_DEV_SHOT += "|jump:2" }
                Set-Content -LiteralPath "$dir/configs/settings.conf" -Value $pref -Encoding ascii
                # One sampler per scene. This reports whole-board power and clocks,
                # separate from the Windows per-process GPU engine samples.
                if ($NvidiaTelemetry) {
                    $monitor = Start-Process -FilePath $monitorExe -WindowStyle Hidden -PassThru `
                        -ArgumentList '--query-gpu=timestamp,index,clocks.gr,clocks.mem,power.draw,pstate','--format=csv','-l','1' `
                        -RedirectStandardOutput "$dir/board.csv" -RedirectStandardError "$dir/board-errors.txt"
                }
                $p = Start-Process -FilePath $exe -WorkingDirectory $dir -WindowStyle Hidden -PassThru
                $samples = @()
                $start = $p.StartTime
                $counter = "\GPU Engine(pid_$($p.Id)_*engtype_3D)\Utilization Percentage"
                Start-Sleep -Seconds 4
                if (!$p.HasExited) {
                    Get-Counter $counter -SampleInterval 1 -MaxSamples ($Seconds-5) -ErrorAction SilentlyContinue | ForEach-Object {
                        if ($_.CounterSamples.Count) {
                            $p.Refresh()
                            if (!$p.HasExited) {
                                $samples += [pscustomobject]@{
                                    Second=($_.Timestamp-$start).TotalSeconds
                                    Gpu=($_.CounterSamples|Measure-Object CookedValue -Sum).Sum
                                    WorkingMB=[Math]::Round($p.WorkingSet64 / 1MB,1)
                                    PrivateMB=[Math]::Round($p.PrivateMemorySize64 / 1MB,1)
                                    CpuSeconds=$p.TotalProcessorTime.TotalSeconds
                                }
                            }
                        }
                    }
                }
                if ($samples) { $samples | Export-Csv "$dir/gpu.csv" -NoTypeInformation }
                if (!$p.WaitForExit(30000)) { $p.Kill(); $p.WaitForExit(); throw "Timed out in $dir" }
                if ($p.ExitCode -ne 0 -or !(Test-Path "$dir/frame.bmp")) { throw "Capture failed in $dir" }
                if ($CutinCapture -and !(Get-ChildItem -LiteralPath $dir -Filter '*.rgba' -File)) {
                    throw "No cut-in captures written in $dir"
                }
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
                if ($scene -eq "video" -and ($log -match "failed to open|live background ready" -or $log -notmatch "video\] clip")) { throw "Video did not open in $dir" }
                if ($scene -in "duel","fx" -and $log -notmatch "MSG_NEW_PHASE") { throw "Missing duel in $dir" }
                if ($scene -eq "fx" -and $log -notmatch "board centre") { throw "Missing effect in $dir" }
                # Exclude the transition and the final screenshot readback.
                $rows = @(Import-Csv "$dir/frame-times.csv" | Where-Object { [double]$_.elapsed_ms -gt 5000 -and [double]$_.elapsed_ms -lt ($Seconds*1000-300) })
                if (!$rows.Count) { throw "No frame data in $dir" }
                $gaps = @($rows | ForEach-Object { [double]$_.gap_ms } | Sort-Object)
                # Include between-effect stalls that the per-effect report excludes.
                # Keep each complete row so CPU, refresh and swap refer to the same frame.
                $longFrames = @($rows | Where-Object { [double]$_.gap_ms -gt (1500.0 / $FrameCap) })
                if ($longFrames.Count) { $longFrames | Export-Csv "$dir/long-frames.csv" -NoTypeInformation }
                $startup = [regex]::Match($log,'Window and graphics context\s+(\d+) ms')
                $firstFrame = [regex]::Match($log,'FIRST FRAME presented\s+(\d+) ms')
                $slow = $gaps | Select-Object -Last ([Math]::Ceiling($gaps.Count / 100))
                $summary = [pscustomobject]@{
                    Scene=$scene; API=$case; Pacing=$Pacing; FrameCap=$FrameCap; VSyncRequested=(!$NoVsync)
                    FPS=[Math]::Round(1000/($gaps|Measure-Object -Average).Average,1)
                    OnePercentLowFPS=[Math]::Round(1000/($slow|Measure-Object -Average).Average,1)
                    WorstMs=$gaps[-1]
                    WindowContextMs=$(if ($startup.Success) { $startup.Groups[1].Value })
                    FirstFrameAfterInitMs=$(if ($firstFrame.Success) { $firstFrame.Groups[1].Value })
                    SwapOver16ms=@($rows | Where-Object { [double]$_.swap_ms -gt 16.67 }).Count
                    SampledPeakWorkingMB=$(if ($samples) { ($samples|Measure-Object WorkingMB -Maximum).Maximum })
                    SampledPeakPrivateMB=$(if ($samples) { ($samples|Measure-Object PrivateMB -Maximum).Maximum })
                    GPUmax=$(if ($samples) { [Math]::Round(($samples|Measure-Object Gpu -Maximum).Maximum,2) })
                    P99ms=$gaps[[Math]::Ceiling($gaps.Count*0.99)-1]
                    LongFrames=$longFrames.Count
                    Over16ms=@($gaps|Where-Object {$_ -gt 16.67}).Count
                    CpuWorkMs=[Math]::Round(($rows|Measure-Object cpu_ms -Average).Average,3)
                    SwapMs=[Math]::Round(($rows|Measure-Object swap_ms -Average).Average,3)
                    GPUavg=$(if($samples){[Math]::Round(($samples|Measure-Object Gpu -Average).Average,2)})
                    SpinMs=$(if($rows[0].PSObject.Properties["spin_ms"]){[Math]::Round(($rows|Measure-Object spin_ms -Average).Average,3)})
                }
                # Older clients have timing columns only. Keep comparisons possible.
                foreach ($counter in 'ui_draws','ui_binds','ui_triangles','ui_culled','ui_reused_bytes') {
                    if (!$rows[0].PSObject.Properties[$counter]) { continue }
                    $stats = $rows | Measure-Object -Property $counter -Average -Maximum
                    $summary | Add-Member -NotePropertyName "${counter}_avg" -NotePropertyValue ([Math]::Round($stats.Average,2))
                    $summary | Add-Member -NotePropertyName "${counter}_peak" -NotePropertyValue $stats.Maximum
                }
                # Time the live animation separately from the ordinary duel.
                # Include these columns for every scene so mixed CSVs stay aligned.
                $effectGaps = @()
                if ($rows[0].PSObject.Properties['cutin']) {
                    $effectGaps = @($rows | Where-Object { [int]$_.cutin -gt 0 } |
                        ForEach-Object { [double]$_.gap_ms } | Sort-Object)
                    if ($scene -eq 'fx' -and !$effectGaps.Count) { throw "No live cut-in frames in $dir" }
                }
                if ($scene -eq 'fx' -and $Effect -eq 'all') {
                    $names = @('ritual','fusion','xyz','synchro','link')
                    $breakdown = foreach ($id in 1..5) {
                        $times = @($rows | Where-Object { [int]$_.cutin -eq $id } |
                            ForEach-Object { [double]$_.gap_ms } | Sort-Object)
                        if (!$times.Count) { throw "Missing $($names[$id-1]) frames in $dir" }
                        [pscustomobject]@{
                            API=$case
                            Effect=$names[$id-1]
                            Frames=$times.Count
                            FPS=[Math]::Round(1000 / ($times | Measure-Object -Average).Average,1)
                            P99ms=$times[[Math]::Ceiling($times.Count * 0.99) - 1]
                            WorstMs=$times[-1]
                            LongFrames=@($times | Where-Object { $_ -gt (1500.0 / $FrameCap) }).Count
                        }
                    }
                    $breakdown | Export-Csv "$dir/effects.csv" -NoTypeInformation
                }
                $summary | Add-Member RefreshWaitMs $(if ($rows[0].PSObject.Properties['refresh_wait_ms']) {
                    [Math]::Round(($rows | Measure-Object refresh_wait_ms -Average).Average,3)
                })
                $summary | Add-Member SkippedClearPct $(if ($rows[0].PSObject.Properties['skipped_clear']) {
                    [Math]::Round(100 * ($rows | Measure-Object skipped_clear -Average).Average, 1)
                })
                # Missing timer samples are unknown, including on translated backends.
                $timings = @($rows | Where-Object { $_.gpu_ms -ne $null -and $_.gpu_ms -ne '' } |
                    ForEach-Object { [double]$_.gpu_ms } | Sort-Object)
                $summary | Add-Member GpuTimerSamples $timings.Count
                $summary | Add-Member GpuTimerAvgMs $(if ($timings.Count) {
                    [Math]::Round(($timings | Measure-Object -Average).Average,4)
                })
                $summary | Add-Member GpuTimerP99Ms $(if ($timings.Count) {
                    $timings[[Math]::Ceiling($timings.Count * 0.99) - 1]
                })
                $summary | Add-Member CutinFrames $effectGaps.Count
                $summary | Add-Member CutinFPS $(if ($effectGaps.Count) {
                    [Math]::Round(1000 / ($effectGaps | Measure-Object -Average).Average, 1)
                })
                $summary | Add-Member CutinP99ms $(if ($effectGaps.Count) {
                    $effectGaps[[Math]::Ceiling($effectGaps.Count * 0.99) - 1]
                })
                $summary | Add-Member CutinLongFrames $(if ($effectGaps.Count) {
                    @($effectGaps | Where-Object { $_ -gt (1500.0 / $FrameCap) }).Count
                })
                $results += $summary
                $results | Export-Csv "$run/summary.csv" -NoTypeInformation
                Write-Output "PASS $scene $case $dir"
            } finally {
                if ($monitor) {
                    if (!$monitor.HasExited) { $monitor.Kill() }
                    $monitor.WaitForExit()
                    $monitor.Dispose()
                }
                # Remove only junctions created in this unique run. Never recurse into targets.
                foreach ($link in $links) {
                    if ($link.LinkType -eq 'Junction' -and ($link.Parent.FullName -eq $dir -or $link.Parent.FullName -eq (Join-Path $dir "assets"))) {
                        [IO.Directory]::Delete($link.FullName, $false)
                    }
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
