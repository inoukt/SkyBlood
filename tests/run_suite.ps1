param(
    [string]$Exe = "i:\skyblood\skyblood.exe",
    [ValidateSet("tier1", "tier2", "all")]
    [string]$Tier = "tier1",
    [ValidateSet("core", "deep")]
    [string]$Profile = "core",
    [string]$Manifest = "i:\skyblood\tests\scenarios.json",
    [string]$Baseline = "",
    [string]$SaveBaseline = "",
    [switch]$KeepTemp
)

$ErrorActionPreference = "Stop"
$env:TMP = "D:\DevTools\blood\tmp"
$env:TEMP = "D:\DevTools\blood\tmp"
$env:SKYBLOOD_NO_FALLBACK = "1"
$env:SKYBLOOD_NO_AUTO_EXT = "1"
if (-not (Test-Path $env:TMP)) { New-Item -ItemType Directory -Path $env:TMP | Out-Null }

if (-not (Test-Path $Exe)) {
    throw "SkyBlood binary not found: $Exe"
}

$data = Get-Content $Manifest -Raw | ConvertFrom-Json
$selected = @()
foreach ($sc in $data.scenarios) {
    $tierOk = ($Tier -eq "all") -or ($sc.tier -eq $Tier)
    $profOk = ($Profile -eq "deep") -or ($sc.profile -eq "core")
    if ($tierOk -and $profOk) { $selected += $sc }
}

if ($selected.Count -eq 0) {
    Write-Host "No scenarios matched Tier=$Tier Profile=$Profile"
    exit 1
}

$runRoot = Join-Path $env:TMP ("sb_suite_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $runRoot | Out-Null
$results = @()
$failuresByCode = @{}

Write-Host "=== SkyBlood Suite Runner ==="
Write-Host "Exe: $Exe | Tier: $Tier | Profile: $Profile | Scenarios: $($selected.Count)"
Write-Host ""

foreach ($sc in $selected) {
    $td = Join-Path $runRoot $sc.id
    New-Item -ItemType Directory -Path $td | Out-Null
    $hintsPath = Join-Path $td "hints.json"
    $prefsPath = Join-Path $td "prefs.json"
    $logPath = Join-Path $td "runs.jsonl"
    $dbgPath = Join-Path $td "skyblood.log"

    if ($sc.PSObject.Properties.Name -contains "seed_hints" -and $sc.seed_hints) {
        [System.IO.File]::WriteAllText($hintsPath, $sc.seed_hints, (New-Object System.Text.UTF8Encoding($false)))
    }

    $env:SKYBLOOD_HINTS = $hintsPath
    $env:SKYBLOOD_PREFS = $prefsPath
    $env:SKYBLOOD_RUNLOG = $logPath
    $env:SKYBLOOD_LOG = $dbgPath
    $env:SKYBLOOD_SCENARIO = $sc.id

    $cliArgs = @("chat", "--backend", $sc.backend, "--mode", $sc.mode)
    if ($sc.target -eq "native") { $cliArgs += "--native" }
    if ($sc.PSObject.Properties.Name -contains "model" -and $sc.model) {
        $cliArgs += @("--model", $sc.model)
    }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $outputLines = $sc.commands | & $Exe @cliArgs 2>&1
    $sw.Stop()
    $stdout = ($outputLines | Out-String)

    $entries = @()
    if (Test-Path $logPath) {
        foreach ($ln in (Get-Content $logPath)) {
            if ($ln.Trim()) {
                try { $entries += ($ln | ConvertFrom-Json) } catch {}
            }
        }
    }

    $reasons = @()
    if ($sc.PSObject.Properties.Name -contains "expect_contains") {
        foreach ($needle in $sc.expect_contains) {
            if ($stdout -notmatch [regex]::Escape($needle)) {
                $reasons += "missing '$needle'"
            }
        }
    }
    if ($sc.PSObject.Properties.Name -contains "expect_not_contains") {
        foreach ($bad in $sc.expect_not_contains) {
            if ($stdout -match [regex]::Escape($bad)) {
                $reasons += "forbidden '$bad'"
            }
        }
    }

    $totalTok = 0
    $maxWall = 0
    $sawWfHit = $false
    $codes = @()
    foreach ($e in $entries) {
        $totalTok += [int64]$e.tok_total
        if ([int64]$e.wall_ms -gt $maxWall) { $maxWall = [int64]$e.wall_ms }
        if ($e.wf_hit -eq $true) { $sawWfHit = $true }
        $codes += [string]$e.code
    }

    if ($sc.PSObject.Properties.Name -contains "expect_wf_hit" -and $sc.expect_wf_hit -eq $true -and -not $sawWfHit) {
        $reasons += "expected local-workflow 0-tok hit"
    }
    if ($sc.PSObject.Properties.Name -contains "expect_code" -and $sc.expect_code) {
        if ($entries.Count -eq 0 -or ($codes -notcontains $sc.expect_code)) {
            $got = if ($codes.Count -gt 0) { $codes -join "," } else { "(none)" }
            $reasons += "expected code '$($sc.expect_code)', got '$got'"
        }
    }
    if ($sc.PSObject.Properties.Name -contains "max_tokens" -and $totalTok -gt [int64]$sc.max_tokens) {
        $reasons += "tokens $totalTok > max $($sc.max_tokens)"
    }
    if ($sc.PSObject.Properties.Name -contains "max_wall_ms" -and $maxWall -gt [int64]$sc.max_wall_ms) {
        $reasons += "wall ${maxWall}ms > max $($sc.max_wall_ms)ms"
    }

    $passed = ($reasons.Count -eq 0)
    $primaryCode = if ($passed) { "PASS" } elseif ($codes.Count -gt 0) { $codes[-1] } else { "ORACLE_MISMATCH" }
    if (-not $passed) {
        if (-not $failuresByCode.ContainsKey($primaryCode)) { $failuresByCode[$primaryCode] = 0 }
        $failuresByCode[$primaryCode]++
    }

    $tag = if ($passed) { "PASS" } else { "FAIL" }
    Write-Host ("[{0}] {1,-30} {2,6} tok  {3,6} ms  ({4})" -f $tag, $sc.id, $totalTok, $sw.ElapsedMilliseconds, $(if ($passed) { $sc.situation } else { $reasons -join "; " }))

    $results += [PSCustomObject]@{
        id = $sc.id
        tier = $sc.tier
        passed = $passed
        code = $primaryCode
        tokens = $totalTok
        wall_ms = $sw.ElapsedMilliseconds
        wf_hit = $sawWfHit
        reasons = ($reasons -join "; ")
    }
}

$passCount = @($results | Where-Object { $_.passed }).Count
$failCount = $results.Count - $passCount
$sumTok = ($results | Measure-Object -Property tokens -Sum).Sum
Write-Host ""
Write-Host "Scorecard: $passCount/$($results.Count) passed | $failCount failed | total tokens: $sumTok"

if ($failuresByCode.Count -gt 0) {
    Write-Host "Failure clusters:"
    foreach ($k in $failuresByCode.Keys) {
        Write-Host "  $k : $($failuresByCode[$k])"
    }
}

if ($Baseline -and (Test-Path $Baseline)) {
    $base = Get-Content $Baseline -Raw | ConvertFrom-Json
    $baseMap = @{}
    foreach ($b in $base) { $baseMap[$b.id] = $b }
    Write-Host "Delta vs baseline:"
    foreach ($r in $results) {
        if ($baseMap.ContainsKey($r.id)) {
            $b = $baseMap[$r.id]
            $dt = $r.tokens - [int64]$b.tokens
            if ($b.passed -and -not $r.passed) {
                Write-Host "  [REGRESSION] $($r.id) (was PASS, now FAIL)"
            } elseif (-not $b.passed -and $r.passed) {
                Write-Host "  [FIXED] $($r.id)"
            } elseif ([math]::Abs($dt) -gt 2000) {
                Write-Host "  [TOKENS] $($r.id): $($b.tokens) -> $($r.tokens) ($dt)"
            }
        }
    }
}

if ($SaveBaseline) {
    $results | ConvertTo-Json -Depth 4 | Set-Content -Path $SaveBaseline -Encoding UTF8
    Write-Host "Saved baseline -> $SaveBaseline"
}

if (-not $KeepTemp) {
    Remove-Item -Recurse -Force $runRoot -ErrorAction SilentlyContinue
}

if ($failCount -gt 0) { exit 1 }
exit 0
