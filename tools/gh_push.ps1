# ===========================================================================
#  gh_push.ps1 —— 不用 git，直接走 GitHub REST API 把项目推上去
#
#  本机没装 git 也没装 gh，但 api.github.com 可达，所以走 Git Data API：
#  blobs -> tree -> commit -> ref，几十个文件一次提交搞定，
#  比 Contents API 逐个 PUT 干净得多。
#
#  用法：
#    $env:GH_TOKEN = "ghp_xxxx"          # classic PAT，勾 repo 权限
#    .\tools\gh_push.ps1 -Repo cs-box -Private
#
#    # 推到已有仓库：
#    .\tools\gh_push.ps1 -Repo cs-box -Existing
#
#  ⚠ 源码里有明文密钥（卡密盐、5E HMAC、主板序列号）。
#    这个仓库必须是私有的 —— -Public 只在确认过风险后才用。
# ===========================================================================

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Repo,
    [string]$Owner = "",
    [switch]$Private,
    [switch]$Public,
    [switch]$Existing,
    [string]$Message = "",
    [string]$Root = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = "Stop"

$token = $env:GH_TOKEN
if (-not $token) { throw "没找到 GH_TOKEN 环境变量。先执行：`$env:GH_TOKEN = 'ghp_xxxx'" }

$Api = "https://api.github.com"
$Headers = @{
    Authorization          = "Bearer $token"
    Accept                 = "application/vnd.github+json"
    "X-GitHub-Api-Version" = "2022-11-28"
    "User-Agent"           = "csbox-gh-push"
}

function Invoke-Gh {
    param([string]$Method, [string]$Path, $Body)
    $uri = if ($Path -like "http*") { $Path } else { "$Api$Path" }
    $args = @{ Method = $Method; Uri = $uri; Headers = $Headers; ContentType = "application/json; charset=utf-8" }
    if ($null -ne $Body) {
        $json = $Body | ConvertTo-Json -Depth 12 -Compress
        $args.Body = [System.Text.Encoding]::UTF8.GetBytes($json)
    }
    try {
        return Invoke-RestMethod @args
    }
    catch {
        $resp = $_.Exception.Response
        if ($resp) {
            $sr = New-Object System.IO.StreamReader($resp.GetResponseStream())
            $txt = $sr.ReadToEnd()
            throw "GitHub API $Method $Path 失败：$($resp.StatusCode) $txt"
        }
        throw
    }
}

# ---------------------------------------------------------------- 所有者
if (-not $Owner) {
    $me = Invoke-Gh -Method GET -Path "/user"
    $Owner = $me.login
    Write-Host "登录身份：$($me.login)"
}

# ---------------------------------------------------------------- 建仓库
$full = "$Owner/$Repo"
if (-not $Existing) {
    $vis = if ($Public) { $false } else { $true }
    Write-Host "创建$(if ($vis) {'私有'} else {'公开'})仓库 $full ..."
    $null = Invoke-Gh -Method POST -Path "/user/repos" -Body @{
        name        = $Repo
        private     = $vis
        auto_init   = $true
        description = "CS Box —— 完美 / 5E 赛前信息工具"
    }
    Start-Sleep -Seconds 2
}
else {
    Write-Host "使用已有仓库 $full"
}

# ---------------------------------------------------------------- 收集文件
$skipDirs = @("build", "dist", ".git", ".vs", ".vscode", ".idea", "_shots", "_inst_test")
$files = @()
foreach ($f in (Get-ChildItem -Path $Root -Recurse -File -Force)) {
    $rel = $f.FullName.Substring($Root.Length).TrimStart('\', '/')
    $top = ($rel -split '[\\/]')[0]
    if ($skipDirs -contains $top) { continue }
    if ($rel -match '\.(exe|dll|o|obj|res|db|db-wal|db-shm|log|tmp)$') { continue }
    if ($f.Length -gt 900000) { Write-Host "  跳过超大文件 $rel"; continue }
    $files += , @{ path = ($rel -replace '\\', '/'); full = $f.FullName }
}
Write-Host "待上传 $($files.Count) 个文件"

# ---------------------------------------------------------------- 建 blob
$entries = @()
$i = 0
foreach ($f in $files) {
    $i++
    $b64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes($f.full))
    $blob = Invoke-Gh -Method POST -Path "/repos/$full/git/blobs" -Body @{ content = $b64; encoding = "base64" }
    $mode = "100644"
    $entries += , @{ path = $f.path; mode = $mode; type = "blob"; sha = $blob.sha }
    if ($i % 10 -eq 0) { Write-Host "  blob $i / $($files.Count)" }
}
Write-Host "  blob 全部完成"

# ---------------------------------------------------------------- 拿基线
$ref = Invoke-Gh -Method GET -Path "/repos/$full/git/ref/heads/main"
$baseSha = $ref.object.sha
$baseCommit = Invoke-Gh -Method GET -Path "/repos/$full/git/commits/$baseSha"
$baseTree = $baseCommit.tree.sha

# ---------------------------------------------------------------- 建 tree
Write-Host "创建 tree ..."
$tree = Invoke-Gh -Method POST -Path "/repos/$full/git/trees" -Body @{
    base_tree = $baseTree
    tree      = $entries
}

# ---------------------------------------------------------------- 提交
if (-not $Message) { $Message = "CS Box C++ 1.08 —— 内核常量加密（obf.h + -s）" }
$commit = Invoke-Gh -Method POST -Path "/repos/$full/git/commits" -Body @{
    message = $Message
    tree    = $tree.sha
    parents = @($baseSha)
}

# ---------------------------------------------------------------- 推 ref
$null = Invoke-Gh -Method PATCH -Path "/repos/$full/git/refs/heads/main" -Body @{
    sha   = $commit.sha
    force = $false
}

Write-Host ""
Write-Host "完成：https://github.com/$full" -ForegroundColor Green
Write-Host "提交：$($commit.sha.Substring(0,7))  $Message"
