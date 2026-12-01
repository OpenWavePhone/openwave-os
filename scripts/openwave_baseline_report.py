#!/usr/bin/env python3
import argparse
import csv
import json
import math
import re
import statistics
import sys
from pathlib import Path

FIELD = re.compile(r'(\w+)=(\S*)')


def fields(line):
    return dict(FIELD.findall(line))


def number(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def parse_run(directory):
    serial = (directory / 'serial.log').read_text(errors='replace')
    run = {'run': directory.name, 'boot': None, 'launches': [], 'memory': {}, 'cpu': [], 'services': {},
           'complete': 'BASELINE END enforcing=1' in serial, 'stops': []}
    label = None
    for raw in serial.splitlines():
        line = raw.strip()
        position = line.find('BASELINE ')
        if position < 0:
            continue
        line = line[position:]
        values = fields(line)
        if line.startswith('BASELINE BOOT '):
            run['boot'] = values
        elif line.startswith('BASELINE LAUNCH '):
            run['launches'].append(values)
        elif line.startswith('BASELINE SERVICE '):
            if number(values.get('started')) is not None:
                run['services'][values.get('name')] = number(values.get('started'))
        elif line.startswith('BASELINE STOP '):
            run['stops'].append(values)
        elif line.startswith('BASELINE CPU '):
            run['cpu'].append(values)
        elif line.startswith('BASELINE MEMORY_BEGIN '):
            label = values.get('label')
            run['memory'][label] = {'meminfo': {}, 'processes': []}
        elif line.startswith('BASELINE MEMORY_END '):
            if label in run['memory']:
                run['memory'][label]['unreadable'] = values.get('unreadable')
            label = None
        elif line.startswith('BASELINE PROC ') and label in run['memory']:
            run['memory'][label]['processes'].append(values)
    for label in run['memory']:
        pattern = re.compile(r'^(MemTotal|MemFree|MemAvailable|Buffers|Cached|Shmem|AnonPages|Slab|SwapTotal|SwapFree):\s+(\d+) kB')
        inside = False
        for raw in serial.splitlines():
            if f'BASELINE MEMORY_BEGIN label={label} ' in raw:
                inside = True
                continue
            if inside and f'BASELINE MEMORY_END label={label} ' in raw:
                break
            if inside:
                match = pattern.match(raw.strip())
                if match:
                    run['memory'][label]['meminfo'][match.group(1)] = int(match.group(2))
    return run


def nearest_rank(values, fraction):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(fraction * len(ordered)) - 1)]


def summary(values):
    if not values:
        return {'n': 0}
    return {'n': len(values), 'median': round(statistics.median(values), 3),
            'p95_nearest_rank': round(nearest_rank(values, 0.95), 3),
            'min': round(min(values), 3), 'max': round(max(values), 3)}


def main(argv=None):
    parser = argparse.ArgumentParser(description='Summarize OW-106 baseline boots')
    parser.add_argument('runs', nargs='+', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args(argv)
    runs = [parse_run(directory) for directory in args.runs]
    args.output.mkdir(parents=True, exist_ok=True)
    rows, boot_rows = [], []
    for run in runs:
        boot = run['boot'] or {}
        boot_rows.append({'run': run['run'], 'complete': run['complete'],
                          **{key: boot.get(key) for key in ('wayland_created', 'session_published', 'init', 'appd', 'ocean', 'session_ready',
                                                            'ready_before_observation', 'catalogue', 'observed')}})
        for launch in run['launches']:
            request = number(launch.get('request'))
            pid, frame = number(launch.get('pid')), number(launch.get('frame'))
            rows.append({'run': run['run'], 'id': launch.get('id'), 'kind': launch.get('kind'),
                         'result': launch.get('result'), 'request': request,
                         'request_to_accepted_ms': round((number(launch.get('accepted')) - request) * 1000) if request is not None and number(launch.get('accepted')) is not None else None,
                         'request_to_pid_ms': round((pid - request) * 1000) if pid is not None and request is not None else None,
                         'request_to_frame_ms': round((frame - request) * 1000) if frame is not None and request is not None else None})
    with (args.output / 'launches.csv').open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]) if rows else ['run'])
        writer.writeheader()
        writer.writerows(rows)
    with (args.output / 'boots.csv').open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(boot_rows[0]))
        writer.writeheader()
        writer.writerows(boot_rows)
    result = {'runs': len(runs), 'complete_runs': sum(run['complete'] for run in runs), 'boot': {}, 'launch': {}, 'memory': {}, 'cpu': {}}
    for key in ('init', 'appd', 'ocean', 'wayland_created', 'session_published', 'session_ready', 'catalogue'):
        values = [number(row[key]) for row in boot_rows if number(row[key]) is not None]
        if key in ('session_ready', 'catalogue'):
            values = [number(row[key]) for row in boot_rows
                      if number(row[key]) is not None and row.get('ready_before_observation') == '0']
        result['boot'][key + '_uptime_s'] = summary(values)
    result['boot']['ready_before_observation_runs'] = sum(1 for row in boot_rows if row.get('ready_before_observation') == '1')
    for application in sorted({row['id'] for row in rows}):
        for kind in ('cold', 'warm'):
            selected = [row for row in rows if row['id'] == application and row['kind'] == kind]
            if not selected:
                continue
            good = [row for row in selected if row['result'] == 'ok']
            result['launch'][f'{application}:{kind}'] = {
                'attempted': len(selected), 'ok': len(good),
                'timeout': sum(row['result'] == 'timeout' for row in selected),
                'rejected': sum(row['result'] == 'rejected' for row in selected),
                'request_to_pid_ms': summary([row['request_to_pid_ms'] for row in good if row['request_to_pid_ms'] is not None]),
                'request_to_frame_ms': summary([row['request_to_frame_ms'] for row in good if row['request_to_frame_ms'] is not None])}
    for label in ('idle-after-boot', 'idle-after-launches'):
        snapshots = [run['memory'][label] for run in runs if label in run['memory']]
        if not snapshots:
            continue
        used = [(snap['meminfo']['MemTotal'] - snap['meminfo']['MemAvailable']) / 1024
                for snap in snapshots if 'MemTotal' in snap['meminfo'] and 'MemAvailable' in snap['meminfo']]
        totals = {}
        for snap in snapshots:
            per = {}
            for process in snap['processes']:
                name = process.get('comm', '?')
                per[name] = per.get(name, 0) + int(process.get('pss_kb') or 0)
            for name, value in per.items():
                totals.setdefault(name, []).append(value / 1024)
        top = sorted(((statistics.median(values), name) for name, values in totals.items()), reverse=True)[:15]
        result['memory'][label] = {'used_mib(MemTotal-MemAvailable)': summary(used),
                                   'mem_total_mib': snapshots[0]['meminfo'].get('MemTotal', 0) / 1024,
                                   'unreadable_processes': [snap.get('unreadable') for snap in snapshots],
                                   'top_pss_mib_median': [{'comm': name, 'pss_mib': round(value, 1)} for value, name in top]}
    for index, label in enumerate(('idle-after-boot', 'idle-after-launches')):
        values = [number(run['cpu'][index].get('busy_permille')) / 10 for run in runs if len(run['cpu']) > index]
        result['cpu'][label + '_busy_percent'] = summary([value for value in values if value is not None])
    names = sorted({name for run in runs for name in run['services']})
    services = {name: summary([run['services'][name] for run in runs if name in run['services']]) for name in names}
    result['services_started_uptime_s'] = dict(sorted(services.items(), key=lambda item: item[1].get('median', 0)))
    result['stop_timeouts'] = sum(len(run['stops']) for run in runs)
    (args.output / 'summary.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
    return 0 if result['complete_runs'] == len(runs) else 1


if __name__ == '__main__':
    sys.exit(main())
