"""Print a compact, local-only comparison of the five preserved WER records."""
import csv
from datetime import datetime, timedelta, timezone
import hashlib
from pathlib import Path, PureWindowsPath
import sys
import uuid

ARCHIVE = Path(r'C:\ProgramData\Microsoft\Windows\WER\ReportArchive')
REPORTS = (
    'c39959bd-a8bb-4379-8885-59c8bbcaa21c',
    '98ada19e-6b72-40e1-ab49-5f43956b7738',
    '315f3f4b-ca7f-45af-a3d4-9ad3294e1bf9',
    '913435f3-63cf-42ce-b871-49c122ab0d00',
    '2ec70048-cde4-4a0f-99b1-8fd7f8c8c8ca',
)


def stamp(ticks):
    epoch = datetime(1601, 1, 1, tzinfo=timezone.utc)
    return (epoch + timedelta(microseconds=ticks // 10)).isoformat(timespec='milliseconds')


def read_report(report_id):
    folder, = ARCHIVE.glob(f'AppCrash_PrimalPrey.exe_*_{report_id}')
    data = (folder / 'Report.wer').read_text(encoding='utf-16')
    result = {}
    count = 0
    for line in data.splitlines():
        key, value = line.split('=', 1)
        count += 1
        if key.startswith('LoadedModule['):
            path = PureWindowsPath(value)
            if path.parent.drive.lower() == 'h:':
                origin = 'app'
            elif 'DriverStore' in path.parts:
                origin = 'driver'
            elif path.parent.name.lower() == 'system32':
                origin = 'system32'
            elif 'DisplayFusion' in path.parts:
                origin = 'DisplayFusion'
            elif 'winsxs' in value.lower():
                origin = 'WinSxS'
            else:
                raise ValueError('Review new module origin before including it')
            key, value = f'module/{origin}/{path.name.lower()}', key[13:-1]
        elif key in ('UI[2]', 'AppPath', 'TargetAppId', 'ApplicationIdentity',
                     'FeatureStaging', 'OsInfo[34].Value', 'OsInfo[35].Value'):
            value = 'sha256:' + hashlib.sha256(value.encode()).hexdigest()[:16]
        if key in result:
            raise ValueError(f'Duplicate {key}')
        result[key] = value
    if result['ReportIdentifier'] != report_id:
        raise ValueError('Mismatched archive')
    session = uuid.UUID(result['AppSessionGuid']).bytes_le
    start = int.from_bytes(session[8:], 'little')
    event = int(result['EventTime'])
    result['derived/fields'] = str(count)
    result['derived/pid_estimate'] = str(int.from_bytes(session[:4], 'little'))
    result['derived/start_UTC_estimate'] = stamp(start)
    result['derived/event_UTC'] = stamp(event)
    result['derived/upload_UTC'] = stamp(int(result['UploadTime']))
    result['derived/age_seconds_estimate'] = f'{(event-start)/10_000_000:.7f}'
    return result


if __name__ == '__main__':
    reports = [read_report(r) for r in REPORTS]
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(['field', 'March1', 'March2', 'May1', 'May2', 'December'])
    for field in sorted(set().union(*reports)):
        writer.writerow([field, *(report.get(field, '') for report in reports)])
