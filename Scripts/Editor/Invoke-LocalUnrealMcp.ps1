param([string]$Method = 'tools/list', [string]$ParamsJson = '{}', [int]$Port = 8000)
$ErrorActionPreference = 'Stop'
$OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$client = Join-Path $PSScriptRoot 'World-MCP.py'
$ParamsJson | & python -X utf8 $client --port $Port "--method=$Method" --params-stdin
exit $LASTEXITCODE
