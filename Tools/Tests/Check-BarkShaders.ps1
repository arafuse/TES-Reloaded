# Compiles the tree bark parallax shaders and checks the contracts the plugin and the engine rely on:
# vs_3_0 output budget, the shared position math the ZFUNC EQUAL follow-up passes need, and the
# registers BarkParallax.cpp uploads to.
$fxc = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.22621.0\x86\fxc.exe'
$shaders = Resolve-Path "$PSScriptRoot\..\..\OblivionReloaded\Shaders"
$out = Join-Path ([IO.Path]::GetTempPath()) 'BarkShaderCheck'
New-Item -ItemType Directory -Force $out | Out-Null
$script:failures = 0

function Fail([string]$Message) {
	Write-Host "FAIL: $Message"
	$script:failures++
}

# Returns the assembly listing, or $null after reporting a failure.
function Get-Assembly([string]$Folder, [string]$Name, [string]$Target) {
	$dir = Join-Path $shaders $Folder
	$source = Join-Path $dir "$Name.hlsl"
	if (-not (Test-Path $source)) { Fail "$Name.hlsl is missing"; return $null }
	$asm = Join-Path $out "$Name.asm"
	$log = Join-Path $out "$Name.log"
	Remove-Item $asm -ErrorAction SilentlyContinue
	cmd /c "`"$fxc`" /nologo /T $Target /E main /I `"$dir`" /Fc `"$asm`" /Fo `"$out\$Name.o`" `"$source`" >`"$log`" 2>&1"
	if ($LASTEXITCODE -ne 0 -or -not (Test-Path $asm)) { Fail "$Name does not compile: $(Get-Content -Raw $log)"; return $null }
	return Get-Content $asm
}

$edited = 'STB2005', 'STB2007', 'STB2009', 'STB2015', 'STB2016'
foreach ($name in @('STB1009') + $edited) {
	$asm = Get-Assembly 'ExtraShaders' "$name.vso" 'vs_3_0'
	if (-not $asm) { continue }
	$outputs = @($asm | Select-String '^\s*dcl_\w+\s+o\d+').Count
	if ($outputs -gt 11) { Fail "$name uses $outputs outputs, vs_3_0 has 11" }
	foreach ($row in 0..3) {
		if (-not ($asm | Select-String "^\s*dp4 (r|o)\d+\.\w+, (c$row, r\d+|r\d+, c$row)\s*$")) { Fail "$name does not transform the position with dp4 against c$row" }
	}
	if ($edited -contains $name -and -not ($asm | Select-String '^\s*dcl_texcoord9 o\d+')) { Fail "$name does not output TEXCOORD9" }
}

foreach ($name in 'BARK2003', 'BARK2012', 'BARK2018', 'BARK2039', 'BARK2041') {
	$asm = Get-Assembly 'POM' "$name.pso" 'ps_3_0'
	if (-not $asm) { continue }
	foreach ($register in 'BarkHeight\s+s12', 'TESR_BarkParallaxData\s+c40', 'BarkTexture\s+c42') {
		if (-not ($asm | Select-String "^//\s+$register\s")) { Fail "$name does not bind $register" }
	}
	$relief = [bool]($asm | Select-String '^\s*\w+ oC1')
	$wantsRelief = $name -in 'BARK2003', 'BARK2012', 'BARK2018'
	if ($relief -ne $wantsRelief) { Fail "$name writes the relief target: $relief, expected $wantsRelief" }
}

if ($script:failures) { Write-Output "$($script:failures) failure(s)"; exit 1 }
Write-Output 'OK: bark shaders'
exit 0
