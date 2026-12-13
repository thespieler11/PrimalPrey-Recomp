"""Summarize completed or interrupted sessions without exposing personal paths."""
import csv, json
from baseline import LAB

def summarize(folder):
    info = json.loads((folder/'session.json').read_text())
    samples = folder/'samples.csv'
    rows = []
    if samples.exists():
        with samples.open(newline='') as f:
            rows = [r for r in csv.DictReader(f) if r.get('window')]
    code = info.get('hex_exit','pending')
    flags = []
    for key in ['original_drift','changed','initial_changes']:
        if info.get(key):
            flags.append(key+'='+', '.join(info[key]))
    if (folder/'warnings.txt').exists():
        flags.append('sampling warnings')
    if (folder/'events.txt').exists() and 'PrimalPrey.exe' in (folder/'events.txt').read_text(errors='replace'):
        flags.append('check Application events')
    if rows:
        end = float(rows[-1]['seconds'])
        warm = [r for r in rows if float(r['seconds'])>=60] or rows
        mem = [int(r['private_bytes'])/1048576 for r in warm]
        handles = [int(r['handles']) for r in warm]
        hung = sum(r['window']=='hung' for r in rows)
        stats = (f"{len(rows)} samples, {hung} hung. From {warm[0]['seconds']}s "
                 f"private MiB {mem[0]:.1f} to {mem[-1]:.1f} (peak {max(mem):.1f}), "
                 f"handles {handles[0]} to {handles[-1]} (peak {max(handles)})")
    else:
        end = 0
        stats = 'Control' if info['control'] else 'No samples'
    return (f"## {folder.name}\n\n{info['route']} | {info.get('seconds',end)}s | exit {code}\n\n"
            +stats+'\n\n'+'\n\n'.join(flags))

if __name__ == '__main__':
    report = '# Phase 1 sessions\n\nPending means running or interrupted. A zero exit alone does not verify gameplay.\n\n'
    report += '\n\n'.join(summarize(f.parent) for f in sorted((LAB/'runs').glob('*/session.json')))
    (LAB/'report.md').write_text(report,encoding='utf8')
    print(report)
