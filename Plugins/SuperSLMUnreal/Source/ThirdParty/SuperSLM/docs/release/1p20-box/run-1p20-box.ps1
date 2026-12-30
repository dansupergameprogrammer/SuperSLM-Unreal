# Engine 1.20.0 box sitting (delta prefix saves, plan superslm-prefix-delta-1p18 §8 S3): the C verb inventory, MSVC
# and clang-cl builds, the X2 export check, the E6 cells, the full precache E1 target (E2/E3/E6, D12 included)
# under the E4 box environment, and the GPU twin's two delta cells (plan §13) and the base origin record's GPU
# cell on one adapter. The run sheet is README.md beside this file.
# Resumable: each step writes <Scratch>\out\<step>.done and is skipped when that file exists; delete it to re-run.
# Run under Windows PowerShell 5.1 from any directory:
#   powershell -ExecutionPolicy Bypass -File D:\_scratch\delta-1p20\src\docs\release\1p20-box\run-1p20-box.ps1
# Steps: verbs, build-msvc, e6-msvc, x2, e1-msvc, build-clangcl, e6-clangcl, gd (default: all, in that order).
# gd (the GPU step) runs on the adapter the engine picks by default (the first hardware adapter by high-performance
# preference); -AdapterIndex N sets SSLM_GPU_ADAPTER_INDEX=N for it, and its done file and logs are then gd-aN.*,
# so one scratch folder holds a sitting per adapter:  ... run-1p20-box.ps1 -Steps gd -AdapterIndex 1
# Exit 0 only when every step passed. It never commits, pushes or deletes anything outside <Scratch>\out.
param(
    [string[]]$Steps = @('verbs', 'build-msvc', 'e6-msvc', 'x2', 'e1-msvc', 'build-clangcl', 'e6-clangcl', 'gd'),
    [string]$Scratch = 'D:\_scratch\delta-1p20',
    # The E4 box environment (MSVC 14.34 dev shell and the SUPERSLM_PRECACHE_* paths), from the 1.14 post-M1 line.
    # It is not on the release line. When the file is absent the script opens the MSVC 14.34 shell itself and the
    # e1-msvc step runs with whatever SUPERSLM_PRECACHE_* inputs the calling session set.
    [string]$E4Env = 'D:\_scratch\e4\src\tests\precache\e4_box_env.ps1',
    [string]$ClangCl = 'clang-cl',
    # The gd step's adapter: a DXGI adapter index for SSLM_GPU_ADAPTER_INDEX; empty leaves the engine's default.
    [ValidatePattern('^(0|[1-9][0-9]?)?$')]
    [string]$AdapterIndex = ''
)
$ErrorActionPreference = 'Stop'
$src = Join-Path $Scratch 'src'
$out = Join-Path $Scratch 'out'
$status = Join-Path $out 'status.txt'
$fixtures = Join-Path $Scratch 'pkv-fixtures'
New-Item -ItemType Directory -Force -Path $out | Out-Null
function Say($t) { $line = "[$(Get-Date -Format o)] $t"; Write-Output $line; Add-Content -LiteralPath $status -Value $line }
function Run([string]$Log, [string]$Exe, [string[]]$A) {
    & $Exe @A *> $Log
    if ($LASTEXITCODE -ne 0) { throw "$Exe exited $LASTEXITCODE ($Log)" }
}
# Every E6 cell id the cloud runs (tools/ci/precache_coverage_cells.json), so the box runs the same population.
function E6Cells() {
    $j = Get-Content (Join-Path $src 'tools\ci\precache_coverage_cells.json') -Raw | ConvertFrom-Json
    return @($j.e1 | Where-Object { $_ -like '*/E6' })
}
function RunCells([string]$Exe, [string[]]$Cells, [string]$Log) {
    & $Exe @Cells *> $Log
    $code = $LASTEXITCODE
    $last = (Get-Content $Log | Select-Object -Last 1)
    Say "  $last"
    if ($code -ne 0) { throw "$Exe exited $code ($Log)" }
}
# A GPU cell: the redirection is inside cmd, because the engine writes to stderr ("# adapter: ..." when
# SSLM_GPU_ADAPTER_INDEX is set, the debug-layer banner), and under Windows PowerShell 5.1 with
# $ErrorActionPreference = 'Stop' a redirected native stderr line is raised as a terminating error.
# Each cell has a time limit (the cells take seconds; the default is 300 s), so a device hang cannot stall an unattended
# sitting: at the limit the cmd this function started is killed with the cell under it (taskkill /T on that one
# process id, and nothing else), and the step is red. taskkill's own output is discarded inside cmd, for the same
# stderr reason.
function RunGpuCell([string]$Exe, [string]$Arg, [string]$Log, [int]$TimeoutSec = 300) {
    $cmd = [System.IO.Path]::ChangeExtension($Log, '.cmd')
    Set-Content -LiteralPath $cmd -Encoding ASCII -Value "@echo off`r`n`"$Exe`" `"$Arg`" > `"$Log`" 2>&1`r`nexit /b %ERRORLEVEL%"
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $env:ComSpec
    $psi.Arguments = "/d /s /c `"`"$cmd`"`""
    $psi.UseShellExecute = $false
    $p = [System.Diagnostics.Process]::Start($psi)
    try {
        if (-not $p.WaitForExit($TimeoutSec * 1000)) {
            & $env:ComSpec /d /c "taskkill /PID $($p.Id) /T /F >nul 2>&1"
            [void]$p.WaitForExit(10000)
            throw "$Exe did not finish in $TimeoutSec s and was killed ($Log)"
        }
        $code = $p.ExitCode
    } finally {
        $p.Dispose()
    }
    $last = (Get-Content $Log | Select-Object -Last 1)
    Say "  $last"
    if ($code -ne 0) { throw "$Exe exited $code ($Log)" }
    # Exit 0 is green only with the cell's own verdict line: a program that printed nothing is not a pass.
    if ("$last" -notmatch 'checks=\d+ failures=0 .*-> PASS\s*$') { throw "$Exe exited 0 without a PASS line ($Log)" }
}

# The MSVC 14.34 x64 developer shell (and, when the E4 environment file exists, its SUPERSLM_PRECACHE_* inputs).
function DevShell() {
    if (Test-Path -LiteralPath $E4Env) { . $E4Env | Out-Null; return }
    if ($env:VCToolsVersion -like '14.34.*') { return }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $lines = $null
    foreach ($vs in @(& $vswhere -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)) {
        $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
        if (-not (Test-Path -LiteralPath $vcvars)) { continue }
        $got = & cmd.exe /d /c "call `"$vcvars`" x64 -vcvars_ver=14.34 >nul 2>&1 && set"
        if ($LASTEXITCODE -eq 0 -and ($got -match '^VCToolsVersion=14\.34\.')) { $lines = $got; break }
    }
    if (-not $lines) { throw 'no Visual Studio install gives MSVC 14.34 (vcvarsall x64 -vcvars_ver=14.34)' }
    foreach ($line in $lines) {
        $at = $line.IndexOf('=')
        if ($at -gt 0) { Set-Item -Path ('env:' + $line.Substring(0, $at)) -Value $line.Substring($at + 1) }
    }
    if ($env:VCToolsVersion -notlike '14.34.*') { throw "MSVC is $env:VCToolsVersion, not 14.34" }
}

$failed = $false
try {
    if (-not (Test-Path (Join-Path $src '.git'))) { throw "$src is not a worktree: run piece P0 of the run sheet first" }
    if (@(git -C $src status --porcelain --untracked-files=no).Count -ne 0) { throw "$src has local changes" }
    $busy = @(Get-Process -Name 'UnrealEditor', 'UnrealEditor-Cmd', 'UnrealBuildTool', 'cl', 'link' -ErrorAction SilentlyContinue)
    if ($busy.Count -gt 0 -or (Test-Path 'D:\_ssu_build_lock')) { throw 'box not clear (an editor, a build or the build lock is present)' }
    $head = (git -C $src rev-parse HEAD).Trim()
    Say "start: tree $head, steps $($Steps -join ',')"
    if (-not (Test-Path (Join-Path $fixtures 'pkv_def.sslm'))) {
        Say 'generating the paged-KV fixtures (tools/gen_paged_kv_fixture.py)'
        Run (Join-Path $out 'fixtures.log') 'python' @((Join-Path $src 'tools\gen_paged_kv_fixture.py'), $fixtures)
    }

    foreach ($stepName in $Steps) {
        # The loop's own variable stays the step's name; $step is its done-file and log tag (gd per adapter).
        $step = if ($stepName -eq 'gd' -and $AdapterIndex -ne '') { "gd-a$AdapterIndex" } else { $stepName }
        if (Test-Path (Join-Path $out "$step.done")) { Say "$step already done: skipped"; continue }
        Say "$step start"
        $bdMsvc = Join-Path $Scratch 'build-msvc'
        $bdClang = Join-Path $Scratch 'build-clangcl'
        if ($stepName -eq 'verbs') {
            # The committed C verb list against the headers' declarations (the list was regenerated when the delta
            # branch was merged onto the release line), and the two 1.20.0 verbs in it.
            . (Join-Path $src 'tests\t2807-api-slot\c_abi_verbs.ps1')
            $new = @(Get-CAbiVerbs (Join-Path $src 'include\superslm') | ForEach-Object Name)
            $old = @(Get-Content (Join-Path $src 'tests\t2807-api-slot\c_abi_verbs.txt') | Where-Object { $_ -and $_ -notmatch '^#' })
            $diff = @(Compare-Object -CaseSensitive $old $new | ForEach-Object { "$($_.SideIndicator) $($_.InputObject)" })
            Say "verbs: the headers declare $($new.Count), c_abi_verbs.txt holds $($old.Count); differences: $($diff -join ', ')"
            if ($diff.Count -ne 0) { throw 'STOP: c_abi_verbs.txt is not the verb list the headers declare' }
            foreach ($v in 'sslm_prefix_assemble', 'sslm_prefix_save_delta') {
                if ($new -cnotcontains $v) { throw "STOP: $v is not declared" }
            }
            $line = [array]::IndexOf(@(Get-Content (Join-Path $src 'tests\t2807-api-slot\c_abi_verbs.txt')), 'sslm_seq_jump_forward') + 1
            Say "verbs: sslm_seq_jump_forward is at line $line of c_abi_verbs.txt (cell 9.X2 expects 48)"
            if ($line -ne 48) { throw 'STOP: cell 9.X2 expects line 48' }
        } elseif ($stepName -like 'build-*') {
            DevShell
            $bd = if ($step -eq 'build-msvc') { $bdMsvc } else { $bdClang }
            $cc = if ($step -eq 'build-msvc') { 'cl' } else { $ClangCl }
            if (-not (Test-Path (Join-Path $bd 'build.ninja'))) {
                Run (Join-Path $out "$step-configure.log") 'cmake' @('-S', $src, '-B', $bd, '-G', 'Ninja',
                    '-DBUILD_TESTING=ON', '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_C_COMPILER=$cc", "-DCMAKE_CXX_COMPILER=$cc")
            }
            Run (Join-Path $out "$step.log") 'cmake' @('--build', $bd, '--target', 'superslm', 'superslm_precache_e1',
                'superslm_precache_unpinned', 'superslm_tests')
        } elseif ($stepName -like 'e6-*') {
            $bd = if ($step -eq 'e6-msvc') { $bdMsvc } else { $bdClang }
            $env:SUPERSLM_PAGED_KV_FIXTURE_DIR = $fixtures
            $env:SUPERSLM_PRECACHE_DELTA_OUT = Join-Path $out "$step-d15"
            New-Item -ItemType Directory -Force -Path $env:SUPERSLM_PRECACHE_DELTA_OUT | Out-Null
            RunCells (Join-Path $bd 'superslm_precache_e1.exe') (E6Cells) (Join-Path $out "$step.log")
            Run (Join-Path $out "$step-oracle.log") 'python' @((Join-Path $src 'tests\precache\check_spd1.py'),
                $env:SUPERSLM_PRECACHE_DELTA_OUT, '--self-test')
            Say "  $(Get-Content (Join-Path $out "$step-oracle.log") | Select-Object -Last 1)"
        } elseif ($stepName -eq 'x2') {
            DevShell
            # X2 exports against the committed verb list and consumed-symbols list.
            Run (Join-Path $out 'x2.log') 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                (Join-Path $src 'tests\t2807-api-slot\build_x2.ps1'), '-Engine', $src, '-Out', (Join-Path $out 'x2'))
        } elseif ($stepName -eq 'e1-msvc') {
            # The whole E1 target (E2, E3, E6 and D12) under the E4 environment, which points at the box's synthetic
            # models, prompts and references; the E6 cells read the generated fixtures through the same variable.
            DevShell
            if (-not (Test-Path -LiteralPath $E4Env)) { Say "  $E4Env is absent: the cells read the calling session's SUPERSLM_PRECACHE_* inputs" }
            Run (Join-Path $out 'e1-list.log') (Join-Path $bdMsvc 'superslm_precache_e1.exe') @('--list')
            RunCells (Join-Path $bdMsvc 'superslm_precache_e1.exe') @() (Join-Path $out 'e1-msvc.log')
        } elseif ($stepName -eq 'gd') {
            # The GPU twin (plan §13): target gd of tests\paged-kv-gpu\build_paged_kv_gpu.bat (pcg_cell_delta on
            # the plain engine, pcg_cell_delta_faults on the allocation-fault engine) and target ao (the base
            # origin record's cell, pcg_cell_base_origin, on the plain engine), built under MSVC 14.34, and
            # the three cells run on one adapter with the generated paged-KV fixtures. The .bat opens VsDevCmd with no
            # toolset version, which leaves an already-open developer shell's toolset standing, so DevShell's 14.34
            # is the one that builds; the .bat prints the toolset and the compiler banner, and they are checked here.
            DevShell
            $bdGd = Join-Path $Scratch 'build-gd'
            $shaders = Join-Path $bdMsvc 'shaders'
            if (-not (Test-Path (Join-Path $shaders '*.cso'))) { throw "no shaders at ${shaders}: run the build-msvc step first" }
            $bat = Join-Path $src 'tests\paged-kv-gpu\build_paged_kv_gpu.bat'
            $buildCmd = Join-Path $out "$step-build.cmd"
            $buildLog = Join-Path $out "$step-build.log"
            # The redirection is inside the .cmd: VsDevCmd may write to stderr, which Run's own redirection would raise.
            Set-Content -LiteralPath $buildCmd -Encoding ASCII -Value "@echo off`r`ncall `"$bat`" `"--out=$bdGd`" `"--shaders=$shaders`" gd ao > `"$buildLog`" 2>&1`r`nexit /b %ERRORLEVEL%"
            Run (Join-Path $out "$step-build-shell.log") 'cmd.exe' @('/d', '/c', $buildCmd)
            $built = @(Get-Content $buildLog)
            $toolset = @($built | Where-Object { $_ -like 'PKVG TOOLSET: MSVC *' } | Select-Object -First 1)
            $banner = @($built | Where-Object { $_ -like '*Compiler Version*' } | Select-Object -First 1)
            Say "  $($toolset -join ''); $($banner -join '')"
            if ($toolset.Count -ne 1 -or $toolset[0] -notlike 'PKVG TOOLSET: MSVC 14.34.*') { throw "STOP: targets gd and ao were not built under MSVC 14.34 ($buildLog)" }
            $gpuCells = 'pcg_cell_delta', 'pcg_cell_delta_faults', 'pcg_cell_base_origin'
            foreach ($cell in $gpuCells) {
                # The .bat exits 0 on a cell that is red by compile or link, so the LINKED line is the build's verdict.
                if (@($built | Where-Object { $_ -match ('\] ' + $cell + ': LINKED') }).Count -ne 1) { throw "STOP: $cell did not build ($buildLog)" }
            }
            # The step's adapter is -AdapterIndex and nothing else: a value inherited from the calling session is set
            # aside for the runs (the done file is named for -AdapterIndex), and put back afterwards.
            $inherited = $env:SSLM_GPU_ADAPTER_INDEX
            try {
                if ($AdapterIndex -ne '') { $env:SSLM_GPU_ADAPTER_INDEX = $AdapterIndex } else { Remove-Item Env:SSLM_GPU_ADAPTER_INDEX -ErrorAction SilentlyContinue }
                $adapter = if ($AdapterIndex -ne '') { "SSLM_GPU_ADAPTER_INDEX=$AdapterIndex" } else { "the engine's default adapter" }
                Say "  adapter: $adapter"
                foreach ($cell in $gpuCells) {
                    $cellLog = Join-Path $out "$step-$cell.log"
                    RunGpuCell (Join-Path $bdGd "bin\$cell.exe") "--fixture-dir=$fixtures" $cellLog
                    $named = @(Get-Content $cellLog | Where-Object { $_ -like '# adapter: *' } | Select-Object -First 1)
                    if ($named.Count -eq 1) { Say "  $cell $($named[0])" }
                }
            } finally {
                if ($null -ne $inherited) { $env:SSLM_GPU_ADAPTER_INDEX = $inherited } else { Remove-Item Env:SSLM_GPU_ADAPTER_INDEX -ErrorAction SilentlyContinue }
            }
        } else {
            throw "unknown step $step"
        }
        New-Item -ItemType File -Force -Path (Join-Path $out "$step.done") | Out-Null
        Say "$step done"
    }
} catch {
    $failed = $true
    Say "FAILED: $($_.Exception.Message)"
}
if ($failed) { exit 1 }
Say 'all steps passed'
exit 0
