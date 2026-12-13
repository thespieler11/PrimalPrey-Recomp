# This file is read as a command by the collector. It never starts the game.
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$filter = @{LogName='Application'; Id=1000; StartTime=$since}
try {
    $items = @(Get-WinEvent -FilterHashtable $filter)
} catch {
    if ($_.FullyQualifiedErrorId -like 'NoMatchingEventsFound*') { $items = @() }
    else { throw }
}
$matchesForRun = foreach ($item in $items) {
    $data = @{}
    foreach ($entry in ([xml]$item.ToXml()).Event.EventData.Data) {
        $data[$entry.Name] = $entry.'#text'
    }
    if ($data.AppName -ne 'PrimalPrey.exe' -or $data.AppPath -ne $gamePath) { continue }
    if ([long]$data.ProcessId -ne $gameProcess) { continue }
    [pscustomobject]@{
        time = $item.TimeCreated.ToString('o')
        record = $item.RecordId
        process = $gameProcess
        module = $data.ModuleName
        version = $data.ModuleVersion
        exception = $data.ExceptionCode
        offset = $data.FaultingOffset
    }
}
ConvertTo-Json -InputObject @($matchesForRun) -Compress
