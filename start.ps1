# Windows 一键启动脚本
# 需要以管理员权限运行（否则无法抓包）
param(
    [string]$Interface = "",
    [string]$Filter = "",
    [switch]$ListInterfaces,
    [switch]$BuildOnly,
    [switch]$NoFrontend
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $ProjectRoot

Write-Host "============================================" -ForegroundColor Cyan
Write-Host "  网络数据包分析工具 - Windows 启动脚本" -ForegroundColor Cyan
Write-Host "============================================" -ForegroundColor Cyan
Write-Host ""

# --- 检查 Npcap SDK ---
function Test-NpcapSDK {
    $sdkPath = "C:\npcap-sdk"
    if (-not (Test-Path $sdkPath)) {
        Write-Host "[!] 未检测到 Npcap SDK ($sdkPath)" -ForegroundColor Yellow
        Write-Host "    请从 https://npcap.com/#download 下载并安装 Npcap SDK" -ForegroundColor Yellow
        Write-Host "    解压到 C:\npcap-sdk 目录" -ForegroundColor Yellow
        return $false
    }
    Write-Host "[✓] Npcap SDK 已找到" -ForegroundColor Green
    return $true
}

# --- 检查 Npcap 运行时 ---
function Test-NpcapRuntime {
    $npcapPath = "C:\Windows\System32\Npcap"
    $npcapDll = "C:\Windows\System32\packet.dll"
    if (-not (Test-Path $npcapDll)) {
        Write-Host "[!] 未检测到 Npcap 运行时" -ForegroundColor Yellow
        Write-Host "    请从 https://npcap.com/#download 下载并安装 Npcap" -ForegroundColor Yellow
        return $false
    }
    Write-Host "[✓] Npcap 运行时已安装" -ForegroundColor Green
    return $true
}

# --- 检查管理员权限 ---
function Test-Administrator {
    $currentUser = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    return $currentUser.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# --- 构建 C++ ---
function Build-Cpp {
    Write-Host ""
    Write-Host "[1/4] 构建 C++ 抓包模块..." -ForegroundColor Blue
    $buildDir = Join-Path $ProjectRoot "build"
    if (-not (Test-Path $buildDir)) { New-Item -ItemType Directory -Path $buildDir | Out-Null }
    Set-Location $buildDir

    cmake .. -G "Visual Studio 17 2022" -A x64 2>&1 | Tee-Object -Variable cmakeOut | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[✗] CMake 配置失败" -ForegroundColor Red
        Write-Host $cmakeOut -ForegroundColor DarkGray
        return $false
    }

    cmake --build . --config Release 2>&1 | Tee-Object -Variable buildOut | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[✗] 编译失败" -ForegroundColor Red
        Write-Host $buildOut -ForegroundColor DarkGray
        return $false
    }

    $exePath = Join-Path $buildDir "Release\packet_sniffer.exe"
    if (-not (Test-Path $exePath)) {
        $exePath = Join-Path $buildDir "packet_sniffer.exe"
    }
    if (Test-Path $exePath) {
        Write-Host "[✓] C++ 编译成功: $exePath" -ForegroundColor Green
        $script:PacketExe = $exePath
        return $true
    }
    Write-Host "[✗] 编译产物未找到" -ForegroundColor Red
    return $false
}

# --- 安装 Python 依赖 ---
function Install-PythonDeps {
    Write-Host ""
    Write-Host "[2/4] 检查 Python 依赖..." -ForegroundColor Blue
    Set-Location (Join-Path $ProjectRoot "backend\python")
    $required = @("websockets", "asyncio")
    $missing = @()
    foreach ($pkg in $required) {
        $check = pip show $pkg 2>$null
        if (-not $check) { $missing += $pkg }
    }
    if ($missing.Count -gt 0) {
        Write-Host "    安装缺失依赖: $($missing -join ', ')" -ForegroundColor Yellow
        pip install -r requirements.txt
        if ($LASTEXITCODE -ne 0) {
            Write-Host "[✗] Python 依赖安装失败" -ForegroundColor Red
            return $false
        }
    }
    Write-Host "[✓] Python 依赖就绪" -ForegroundColor Green
    return $true
}

# --- 安装前端依赖 ---
function Install-FrontendDeps {
    if ($NoFrontend) { return $true }
    Write-Host ""
    Write-Host "[3/4] 检查前端依赖..." -ForegroundColor Blue
    Set-Location (Join-Path $ProjectRoot "frontend")
    if (-not (Test-Path "node_modules")) {
        Write-Host "    安装 npm 依赖 (这可能需要几分钟)..." -ForegroundColor Yellow
        npm install
        if ($LASTEXITCODE -ne 0) {
            Write-Host "[✗] 前端依赖安装失败" -ForegroundColor Red
            return $false
        }
    }
    Write-Host "[✓] 前端依赖就绪" -ForegroundColor Green
    return $true
}

# --- 主流程 ---
try {
    $hasNpcapSDK = Test-NpcapSDK
    $hasNpcapRuntime = Test-NpcapRuntime
    $isAdmin = Test-Administrator

    if (-not $isAdmin) {
        Write-Host ""
        Write-Host "[!] 建议以管理员身份运行（否则可能无法抓包）" -ForegroundColor Yellow
    }

    if ($ListInterfaces) {
        if (-not $hasNpcapRuntime) { exit 1 }
        if (-not (Build-Cpp)) { exit 1 }
        Write-Host ""
        & $PacketExe --list
        exit 0
    }

    if ($BuildOnly) {
        if (-not $hasNpcapSDK) { exit 1 }
        if (-not (Build-Cpp)) { exit 1 }
        Write-Host ""
        Write-Host "构建完成！" -ForegroundColor Green
        exit 0
    }

    # 完整启动
    if (-not $hasNpcapSDK -or -not $hasNpcapRuntime) {
        Write-Host ""
        Write-Host "[!] 依赖不完整，请安装上面提到的组件后重试" -ForegroundColor Red
        exit 1
    }

    if (-not (Build-Cpp)) { exit 1 }
    if (-not (Install-PythonDeps)) { exit 1 }
    if (-not (Install-FrontendDeps)) { exit 1 }

    Write-Host ""
    Write-Host "[4/4] 启动所有服务..." -ForegroundColor Blue
    Write-Host ""

    $processes = @()

    # 启动 C++ 抓包模块
    $cppArgs = @()
    if ($Interface) { $cppArgs += @("--interface", $Interface) }
    if ($Filter) { $cppArgs += @("--filter", $Filter) }
    $cppProc = Start-Process -FilePath $PacketExe -ArgumentList $cppArgs `
        -NoNewWindow -PassThru -RedirectStandardOutput "cpp_out.log" -RedirectStandardError "cpp_err.log"
    $processes += @{ Name = "C++ 抓包模块"; Proc = $cppProc }
    Write-Host "    [PID $($cppProc.Id)] C++ 抓包模块已启动" -ForegroundColor Green

    Start-Sleep -Seconds 1

    # 启动 Python WebSocket 服务
    Set-Location (Join-Path $ProjectRoot "backend\python")
    $pyProc = Start-Process -FilePath "python" -ArgumentList "server.py" `
        -NoNewWindow -PassThru -RedirectStandardOutput "py_out.log" -RedirectStandardError "py_err.log"
    $processes += @{ Name = "Python WebSocket"; Proc = $pyProc }
    Write-Host "    [PID $($pyProc.Id)] Python WebSocket 服务已启动 (ws://localhost:8765)" -ForegroundColor Green

    Start-Sleep -Seconds 1

    # 启动前端
    if (-not $NoFrontend) {
        Set-Location (Join-Path $ProjectRoot "frontend")
        $feProc = Start-Process -FilePath "npm" -ArgumentList "run", "dev" `
            -NoNewWindow -PassThru -RedirectStandardOutput "fe_out.log" -RedirectStandardError "fe_err.log"
        $processes += @{ Name = "前端开发服务器"; Proc = $feProc }
        Write-Host "    [PID $($feProc.Id)] 前端开发服务器已启动 (http://localhost:3000)" -ForegroundColor Green
    }

    Write-Host ""
    Write-Host "============================================" -ForegroundColor Cyan
    Write-Host "  所有服务已启动！" -ForegroundColor Green
    Write-Host "  前端地址: http://localhost:3000" -ForegroundColor Cyan
    Write-Host "  WebSocket: ws://localhost:8765" -ForegroundColor Cyan
    Write-Host "  按 Ctrl+C 停止所有服务" -ForegroundColor Yellow
    Write-Host "============================================" -ForegroundColor Cyan
    Write-Host ""

    # 等待用户中断
    try {
        while ($true) {
            foreach ($p in $processes) {
                if ($p.Proc.HasExited) {
                    Write-Host "[!] $($p.Name) (PID $($p.Proc.Id)) 已意外退出" -ForegroundColor Red
                }
            }
            Start-Sleep -Seconds 3
            # 检查是否所有进程都死了
            $allDead = $processes | ForEach-Object { $_.Proc.HasExited } | Where-Object { $_ -eq $false }
            if (-not $allDead) {
                Write-Host "所有进程均已退出" -ForegroundColor Yellow
                break
            }
        }
    }
    finally {
        Write-Host ""
        Write-Host "正在停止所有服务..." -ForegroundColor Yellow
        foreach ($p in $processes) {
            try {
                if (-not $p.Proc.HasExited) {
                    Stop-Process -Id $p.Proc.Id -Force
                    Write-Host "    已停止: $($p.Name) (PID $($p.Proc.Id))" -ForegroundColor Gray
                }
            } catch {}
        }
    }
}
finally {
    Set-Location $ProjectRoot
}
