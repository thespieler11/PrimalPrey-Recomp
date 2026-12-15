# Compare file offsets, typed call operands and the installed Windows SDK.
# The resulting names describe static candidates, not a captured frame.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ScratchImage,
    [string]$SdkUm = 'C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um',
    [switch]$Check
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage
$decl = Get-Content -Raw -LiteralPath (Join-Path $SdkUm 'd3d.h')
$draw = Get-Content -Raw -LiteralPath (Join-Path $SdkUm 'ddraw.h')
$types = Get-Content -Raw -LiteralPath (Join-Path $SdkUm 'd3dtypes.h')

function Confirm-RendererFact([bool]$OK, [string]$What) {
    if (!$OK) { throw "Renderer evidence mismatch: $What" }
}

# Compute the 32-bit COM offsets including the inherited IUnknown methods.
$slot = @{}
foreach ($name in 'IDirect3D7','IDirect3DDevice7','IDirect3DVertexBuffer7') {
    $body = [regex]::Match($decl, "(?s)DECLARE_INTERFACE_\($name,\s*IUnknown\)\s*\{(.*?)\};").Groups[1].Value
    $offset = 0
    foreach ($m in [regex]::Matches($body, 'STDMETHOD(?:_\(ULONG,\s*|\()(\w+)')) {
        $slot.Add("$name.$($m.Groups[1].Value)", $offset)
        $offset += 4
    }
    Confirm-RendererFact ($slot["$name.Release"] -eq 8) $name
}
function Test-ComSite([int]$VA, [string]$Method) {
    $at = $VA - $ImageBase
    $mode = $ImageBytes[$at+1] -band 0xF8
    $delta = switch ($mode) {
        0x50 { [int]$ImageBytes[$at+2] }
        0x90 { Read-ImageWord ($VA+2) }
        default { -1 }
    }
    Confirm-RendererFact ($ImageBytes[$at] -eq 0xFF -and $slot[$Method] -eq $delta) "$Method $(Format-ImageVA $VA)"
}
function Test-IID($Header, $Name, [int]$VA, [int[]]$Uses) {
    $match = [regex]::Match($Header, "DEFINE_GUID\(\s*IID_$Name,\s*([^)]+)\)")
    $a = @([regex]::Matches($match.Groups[1].Value, '0x[0-9A-Fa-f]+') | ForEach-Object {
        [Convert]::ToUInt32($_.Value.Substring(2),16)
    })
    $guid = [BitConverter]::GetBytes([uint32]$a[0]) + [BitConverter]::GetBytes([uint16]$a[1]) +
            [BitConverter]::GetBytes([uint16]$a[2]) + [byte[]]$a[3..10]
    Confirm-RendererFact ($a.Count -eq 11 -and $ByteEncoding.GetString($guid) -ceq $ImageText.Substring($VA-$ImageBase,16)) $Name
    foreach ($use in $Uses) {
        Confirm-RendererFact ($ImageBytes[$use-$ImageBase] -eq 0x68 -and (Read-ImageWord ($use+1)) -eq $VA) "$Name push"
    }
}
Test-IID $draw 'IDirectDraw7' 0x5CA558 @(0x483248,0x54CF2F,0x54DD14)
Test-IID $decl 'IDirect3D7' 0x5CA348 @(0x52AC84,0x54CF6A)
$entry = Get-NativeImports | Where-Object Name -CEQ DirectDrawCreateEx
Confirm-RendererFact ($entry.VA -eq 0x5C0000 -and (Read-ImageWord 0x59BAC8) -eq $entry.VA -and
    [BitConverter]::ToUInt16($ImageBytes,0x59BAC6-$ImageBase) -eq 0x25FF) 'DirectDrawCreateEx import jump'
foreach ($call in 0x54CF42,0x54DD28,0x50A306) {
    $target = if ($call -eq 0x50A306) { 0x4FEB90 } else { 0x59BAC6 }
    Confirm-RendererFact ($ImageBytes[$call-$ImageBase] -eq 0xE8 -and
        $call + 5 + [BitConverter]::ToInt32($ImageBytes,$call+1-$ImageBase) -eq $target) "call $(Format-ImageVA $call)"
}
foreach ($v in 0x52ACDA,0x52AD5C) { Test-ComSite $v 'IDirect3D7.CreateDevice' }
Confirm-RendererFact ($ImageBytes[0x52ACD0-$ImageBase] -eq 0x38 -and
    $ImageBytes[0x52AD55-$ImageBase] -eq 0x38) 'device output field'

# Vertex formats and operations are SDK symbols, independent of the parser class name.
$fvf = @{}
foreach ($m in [regex]::Matches($types,'#define\s+D3DFVF_(\w+)\s+0x([a-fA-F0-9]+)')) {
    $fvf[$m.Groups[1].Value] = [Convert]::ToInt32($m.Groups[2].Value,16)
}
$ops = 0
foreach ($op in 'TRANSFORM','CLIP','LIGHT') {
    $bit = [regex]::Match($types,"#define\s+D3DVOP_$op\s+\(1\s*<<\s*(\d+)\)")
    Confirm-RendererFact $bit.Success $op
    $ops = $ops -bor (1 -shl [int]$bit.Groups[1].Value)
}
$xyz = $fvf.XYZ -bor $fvf.DIFFUSE
$mesh = $xyz -bor $fvf.NORMAL -bor $fvf.TEX2
$projected = $fvf.XYZRHW -bor $fvf.DIFFUSE -bor $fvf.SPECULAR -bor $fvf.TEX2
Confirm-RendererFact ($types -cmatch 'D3DPT_LINELIST\s*=\s*2\b' -and
    $types -cmatch 'D3DPT_TRIANGLELIST\s*=\s*4\b' -and
    $types -cmatch 'D3DPT_TRIANGLESTRIP\s*=\s*5\b') 'primitive type IDs'
foreach ($site in 0x52AE3D,0x52AE7F) {
    Test-ComSite $site 'IDirect3D7.CreateVertexBuffer'
    $fmt = if ($site -eq 0x52AE3D) { $mesh } else { $projected }
    Confirm-RendererFact ((Read-ImageWord ($site-17)) -eq $fmt -and
        (Read-ImageWord ($site-9)) -eq 1450) "VB descriptor $(Format-ImageVA $site)"
}
Confirm-RendererFact ((Read-ImageWord 0x4FEC40) -eq 1450 -and $ImageBytes[0x4FEBAF-$ImageBase] -eq 0x64 -and
    $ImageBytes[0x4FEBB2-$ImageBase] -eq 0x68 -and $ImageBytes[0x52AE15-$ImageBase] -eq 0x64 -and
    $ImageBytes[0x52AE57-$ImageBase] -eq 0x68) 'batch size and buffer fields'
foreach ($pair in @(@(0x4FEBB9,0x500BDA,0x74,0x38),@(0x4FEBBF,0x500BD6,0x7C,0x34))) {
    $save = $pair[0]-$ImageBase
    $load = $pair[1]-$ImageBase
    Confirm-RendererFact ($ImageBytes[$save] -eq 0x89 -and $ImageBytes[$load] -eq 0x8B -and
        $ImageBytes[$save+1] -eq $pair[2] -and $ImageBytes[$load+1] -eq $pair[2] -and
        $ImageBytes[$save+3] -eq $pair[3] -and $ImageBytes[$load+3] -eq $pair[3]) 'VB pointer spill and reload'
}
foreach ($site in 0x4FEC52,0x500BEC) {
    $branch = $site+8
    $dest = if ($site -eq 0x4FEC52) { 0x4FED8B } else { 0x500D0B }
    Confirm-RendererFact ((Read-ImageWord ($site+3)) -eq 0x49A6 -and $ImageBytes[$site+7-$ImageBase] -eq 0 -and
        [BitConverter]::ToUInt16($ImageBytes,$branch-$ImageBase) -eq 0x850F -and
        $branch+6+[BitConverter]::ToInt32($ImageBytes,$branch+2-$ImageBase) -eq $dest) 'batch branch'
}
foreach ($site in 0x4FED31,0x500BE1) { Test-ComSite $site 'IDirect3DVertexBuffer7.Unlock' }
foreach ($site in 0x4FED4E,0x500CDA) {
    Test-ComSite $site 'IDirect3DVertexBuffer7.ProcessVertices'
    $n = $site-$ImageBase
    Confirm-RendererFact ((Read-ImageWord ($site-5)) -eq $ops -and $ImageBytes[$n-6] -eq 0x68 -and
        $ImageBytes[$n-10] -eq 0x56 -and $ImageBytes[$n-1] -eq 0x57) 'process source, destination and flags'
}
foreach ($site in 0x4FED71,0x500CFD) {
    Test-ComSite $site 'IDirect3DDevice7.DrawIndexedPrimitiveVB'
    $reg = if ($site -eq 0x4FED71) { 0x57 } else { 0x56 }
    Confirm-RendererFact ($ImageBytes[$site-$ImageBase-4] -eq $reg -and
        $ImageBytes[$site-$ImageBase-2] -eq 4) "draw buffer $(Format-ImageVA $site)"
}
$indexed = @(0x4FEDB4,0x500D34,0x500DE3,0x50162F,0x501648,0x50CABE,0x50CCA2)
$direct = @(0x50B671,0x50C38D,0x50C8C2,0x513485,0x52A5AC)
foreach ($site in $indexed) { Test-ComSite $site 'IDirect3DDevice7.DrawIndexedPrimitive' }
foreach ($site in $direct) { Test-ComSite $site 'IDirect3DDevice7.DrawPrimitive' }
Confirm-RendererFact ($ImageBytes[0x500DD2-$ImageBase] -eq 0xEB -and
    0x500DD4 + $ImageBytes[0x500DD3-$ImageBase] -eq 0x500DE2) 'shared draw branch'
foreach ($site in 0x4FEDB4,0x500D34,0x500DE3,0x501648) {
    Confirm-RendererFact ($ImageBytes[$site-2-$ImageBase] -eq 2) 'line-list primitive argument'
}
foreach ($site in 0x500DD0,0x50162C,0x50B66E,0x50CABB,0x50CC9D,0x513482,0x52A5A9) {
    Confirm-RendererFact ([BitConverter]::ToUInt16($ImageBytes,$site-$ImageBase) -eq 0x46A) 'triangle-list primitive argument'
}
foreach ($site in 0x50C388,0x50C8BF) {
    Confirm-RendererFact ([BitConverter]::ToUInt16($ImageBytes,$site-$ImageBase) -eq 0x56A) 'triangle-strip primitive argument'
}
foreach ($site in 0x4FEDAC,0x500D2C,0x500DDB,0x501640,0x500DCB,0x501627,0x50CAB6,0x50CC98,0x50C383,0x50C8B8) {
    $expected = if ($site -in 0x50C383,0x50C8B8) { $xyz -bor $fvf.NORMAL -bor $fvf.TEX1 }
        elseif ($site -in 0x500DCB,0x501627,0x50CAB6,0x50CC98) { $mesh } else { $xyz -bor $fvf.TEX1 }
    Confirm-RendererFact ($ImageBytes[$site-$ImageBase] -eq 0x68 -and (Read-ImageWord ($site+1)) -eq $expected) "FVF $(Format-ImageVA $site)"
}
foreach ($site in 0x50B66C,0x51347E) {
    Confirm-RendererFact ($ImageBytes[$site-$ImageBase] -eq 0x6A -and $ImageBytes[$site+1-$ImageBase] -eq $xyz) 'untextured XYZ'
}
$lit = $xyz -bor $fvf.RESERVED1 -bor $fvf.SPECULAR -bor $fvf.TEX1
Confirm-RendererFact ($ImageBytes[0x52A5A4-$ImageBase] -eq 0x68 -and (Read-ImageWord 0x52A5A5) -eq $lit) 'lit XYZ'

foreach ($site in 0x4FAD98,0x4FADF5,0x4FAE09,0x4FAE2A,0x4FAE9E) { Test-ComSite $site 'IDirect3DDevice7.SetTexture' }
Test-ComSite 0x4FADB5 'IDirect3DDevice7.SetMaterial'
Test-ComSite 0x52B092 'IDirect3DDevice7.SetViewport'
foreach ($site in 0x50A3E6,0x50A5C0,0x50DF3C,0x52B24C,0x52B2A9) { Test-ComSite $site 'IDirect3DDevice7.SetLight' }
foreach ($site in 0x50A3F8,0x50A5DA,0x50A615,0x50A641,0x50DF4E,0x50DF89,0x50DFBF,0x52B1C0,0x52B208,0x52B258,0x52B2BF) {
    Test-ComSite $site 'IDirect3DDevice7.LightEnable'
}

# Restrict this survey to the reviewed parser and device setup windows. A
# matching virtual offset elsewhere says nothing about the receiver type.
$enums = @{}
foreach ($m in [regex]::Matches($types,'(D3DRENDERSTATE_|D3DTSS_)(\w+)\s*=\s*(\d+)')) {
    $prefix = $m.Groups[1].Value
    $enums["$prefix$($m.Groups[3].Value)"] = $prefix + $m.Groups[2].Value
}
Confirm-RendererFact ($ImageBytes[0x4FA76E-$ImageBase] -eq 0xBD -and (Read-ImageWord 0x4FA76F) -eq 1) 'EBP stage selector'
$registerPush = @{ 0x4FAB02 = 3; 0x4FAE45 = 8; 0x4FAEBA = 5 }
$stageZero = @{ 0x4E9A29 = 0x4E9A1F; 0x4E9B1C = 0x4E9B15 }
$code = $Sections | Where-Object Name -CEQ '.text'
$records = foreach ($m in [regex]::Matches($code.Text,'\xff[\x50-\x57]\x50|\xff[\x90-\x97]\x94\0\0\0')) {
    $site = $code.Start + $m.Index
    if (($site -lt 0x4F8000 -or $site -ge 0x510000) -and
        $site -notin 0x4E091B,0x4E096F,0x4E9A29,0x4E9B1C,0x52AE0E) { continue }
    $stage = $m.Length -eq 6
    $method = if ($stage) { 'SetTextureStageState' } else { 'SetRenderState' }
    Test-ComSite $site "IDirect3DDevice7.$method"
    $prefix = if ($stage) { 'D3DTSS_' } else { 'D3DRENDERSTATE_' }
    $window = $code.Text.Substring($m.Index-34,34)
    if ($site -eq 0x4E091B) {
        $device = 0x4E08B7
        Confirm-RendererFact ($ImageBytes[0x4E08B8-$ImageBase] -eq 0x7A -and
            $ImageBytes[0x4E08C1-$ImageBase] -eq 0x2F -and $ImageBytes[$site-1-$ImageBase] -eq 0x57) 'device in EDI'
    } elseif ($site -eq 0x50D140) {
        $device = 0x50D0E9
        Confirm-RendererFact ($ImageBytes[0x50D0F3-$ImageBase] -eq 0x8B -and
            (Read-ImageWord 0x50D0F5) -eq 0x28244489 -and (Read-ImageWord 0x50D138) -eq 0x2824448B) 'saved device'
    } elseif ($site -eq 0x52AE0E) {
        $device = 0x52ADC8
    } else {
        $loads = [regex]::Matches($window,'\x8B[\x40-\x7f]\x38')
        Confirm-RendererFact ($loads.Count -gt 0) "device field near $(Format-ImageVA $site)"
        $device = $site - 34 + $loads[$loads.Count-1].Index
    }
    Confirm-RendererFact ($ImageBytes[$device-$ImageBase+2] -eq 0x38) 'device displacement'
    if ($stageZero.ContainsKey($site)) {
        # The final literal in these two calls is the stage number.
        $push = $stageZero[$site]
        $zero = if ($site -eq 0x4E9A29) { 0x4E9A21 } else { 0x4E9B19 }
        Confirm-RendererFact ($ImageBytes[$push-$ImageBase] -eq 0x6A -and
            [BitConverter]::ToUInt16($ImageBytes,$zero-$ImageBase) -eq 0x6A) 'stage zero'
        $id = [int]$ImageBytes[$push+1-$ImageBase]
        $source = 'immediate'
    } elseif ($registerPush.ContainsKey($site)) {
        $push = $site - $registerPush[$site]
        Confirm-RendererFact ($ImageBytes[$push-$ImageBase] -eq 0x55) 'EBP argument'
        $id = 1
        $source = 'EBP candidate'
    } else {
        $literals = [regex]::Matches($window,'(?s)\x6a.|\x68.\x00\x00\x00')
        Confirm-RendererFact ($literals.Count -gt 0) "selector near $(Format-ImageVA $site)"
        $last = $literals[$literals.Count-1]
        $push = $site - 34 + $last.Index
        $id = [int][char]$last.Value[1]
        $source = 'immediate'
    }
    $state = $enums["$prefix$id"]
    Confirm-RendererFact ([bool]$state) "SDK selector $prefix$id"
    [pscustomobject]@{ call = Format-ImageVA $site; method = $method; field = Format-ImageVA $device
        argument = Format-ImageVA $push; selector = $id; state = $state; source = $source }
}
$rs = @($records | Where-Object method -EQ SetRenderState)
$ts = @($records | Where-Object method -EQ SetTextureStageState)
Confirm-RendererFact ($ImageText.Substring(0x4F8950-$ImageBase,161) -ceq
    $ImageText.Substring(0x50D8D0-$ImageBase,161)) 'matching state initialization sequences'
Confirm-RendererFact ($rs.Count -eq 48 -and $ts.Count -eq 19 -and
    @($rs.state | Sort-Object -Unique).Count -eq 29 -and @($ts.state | Sort-Object -Unique).Count -eq 14) 'state counts'
$lines = @('call_va,method,device_field_va,selector_push_va,selector_id,state,source')
$lines += foreach ($r in $records) {
    $r.call,$r.method,$r.field,$r.argument,$r.selector,$r.state,$r.source -join ','
}
Write-NativeMap 'D3D7-STATES.csv' $lines -Check:$Check
"Device and VB sites matched. SetRenderState=$($rs.Count) ($(@($rs.state|Sort-Object -Unique).Count) IDs), SetTextureStageState=$($ts.Count) ($(@($ts.state|Sort-Object -Unique).Count) IDs)."
