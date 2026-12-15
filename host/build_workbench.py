#!/usr/bin/env python3
"""Bundle host experiment results AND verified QNX 8.0 target evidence into a
single offline, zero-dependency HTML workbench.

Usage:
  python3 host/build_workbench.py [--input results/experiment-results.json]
                                  [--qnx-bundle results/qnx-target/qnx-evidence-bundle.json]
                                  [--output host/workbench.html]

Host simulation results and real QNX 8.0 target receipts remain strictly
separated and explicitly labeled inside the viewer.
"""
from pathlib import Path
import argparse
import json

ROOT = Path(__file__).resolve().parents[1]


def safe_json_embed(obj) -> str:
    payload = json.dumps(obj, ensure_ascii=False, separators=(',', ':'), allow_nan=False)
    return payload.replace('<', '\\u003c').replace('\u2028', '\\u2028').replace('\u2029', '\\u2029')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--input', type=Path, default=ROOT / 'results/experiment-results.json')
    ap.add_argument('--qnx-bundle', type=Path, default=ROOT / 'results/qnx-target/qnx-evidence-bundle.json')
    ap.add_argument('--output', type=Path, default=ROOT / 'host/workbench.html')
    args = ap.parse_args()

    data = json.loads(args.input.read_text(encoding='utf-8'))
    if not isinstance(data, dict) or not all(k in data for k in ('config', 'summary', 'samples')):
        raise SystemExit('Expected an experiment result with config, summary and samples')
    if data['config'].get('qnx_executed') is not False:
        raise SystemExit('Expected host simulation manifest (qnx_executed=false) for --input')
    if len(data['samples']) != 20 or not all(s.get('trace') and s.get('witness') for s in data['samples']):
        raise SystemExit('Expected all 5 scenarios x 4 methods, each with a trace and witness')

    qnx_data = {"qnx_verified": False}
    if args.qnx_bundle.exists():
        raw_qnx = json.loads(args.qnx_bundle.read_text(encoding='utf-8'))
        # Embed compact verified bundle (strip raw verbose user_events_sample beyond 80 to keep HTML snappy)
        compact_kev = {}
        for k, tr in raw_qnx.get('kev_traces', {}).items():
            compact_kev[k] = {
                'trace_file': tr.get('trace_file'),
                'cycles_per_sec': tr.get('cycles_per_sec'),
                'total_trace_lines': tr.get('total_trace_lines'),
                'buffer_drop_lines': tr.get('buffer_drop_lines'),
                'comm_counts': tr.get('comm_counts'),
                'user_event_total': tr.get('user_event_total'),
                'user_event_counts': tr.get('user_event_counts'),
                'timelens_processes': tr.get('timelens_processes'),
                'focus_window_ms': tr.get('focus_window_ms'),
                'swimlane': tr.get('swimlane', [])[:240],
                'user_events_sample': tr.get('user_events_sample', [])[:60],
            }
        qnx_data = dict(raw_qnx)
        qnx_data['kev_traces'] = compact_kev

    template = (ROOT / 'host/workbench.template.html').read_text(encoding='utf-8')
    out_html = (
        template
        .replace('__EXPERIMENT_DATA__', safe_json_embed(data))
        .replace('__QNX_EVIDENCE__', safe_json_embed(qnx_data))
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(out_html, encoding='utf-8')
    print(f'Built {args.output} ({args.output.stat().st_size:,} bytes) '
          f'[host={args.input.name}, qnx_verified={qnx_data.get("qnx_verified")}]')


if __name__ == '__main__':
    main()
