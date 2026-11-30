$ErrorActionPreference = 'Stop'

# Resolve the script relative to this file and translate its path for WSL.
$buildScript = Join-Path $PSScriptRoot 'build.sh'
$linuxBuildScript = wsl.exe -d Ubuntu --exec wslpath -a -u $buildScript
if ($LASTEXITCODE -ne 0) {
    throw 'Could not resolve the build script path in Ubuntu.'
}

# Send the C source on standard input, using the same build mode as start-visual.cmd.
$addSource = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'add.c') -Raw
$addSource | wsl.exe -d Ubuntu -u root --exec bash $linuxBuildScript --source-stdin
if ($LASTEXITCODE -ne 0) {
    throw "The Linux image build exited with code $LASTEXITCODE."
}
