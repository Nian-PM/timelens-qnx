#!/usr/bin/env python3
"""Real headless Chrome verification for all 4 TimeLens Workbench views."""
import argparse
import json
from pathlib import Path
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--executable', help='Optional existing Chromium/Chrome executable')
    args = ap.parse_args()
    errors = []
    with sync_playwright() as p:
        kwargs = dict(headless=True, args=['--no-sandbox'])
        if args.executable:
            kwargs['executable_path'] = args.executable
        browser = p.chromium.launch(**kwargs)
        page = browser.new_page(viewport={'width': 1440, 'height': 960}, device_scale_factor=1)
        page.on('pageerror', lambda e: errors.append(str(e)))
        page.goto((ROOT / 'host/workbench.html').as_uri())

        # View 01: Closed-Loop Action Lab (all 5 scenarios x 3 baselines + playback)
        for scenario in ['clean', 'cache_retimestamp', 'calibration_mix', 'unknown_lineage', 'unmodeled_slip']:
            page.locator(f'[data-scenario="{scenario}"]').click()
            for method in ['latest_pose', 'header_alignment', 'gate_only']:
                page.locator('#baseline').select_option(method)
                assert page.locator('#leftStats .stat').count() == 3
                page.locator('#inspectBase').click()
                assert page.locator('#facts').inner_text()
                page.locator('#inspectTL').click()
        page.locator('[data-scenario="cache_retimestamp"]').click()
        page.locator('#baseline').select_option('header_alignment')
        page.locator('#scrubber').fill('0.50')
        assert page.locator('#time').inner_text() == '0.500'
        page.locator('#play').click()
        page.wait_for_timeout(350)
        assert float(page.locator('#time').inner_text()) > .5
        page.locator('#play').click()
        page.locator('#jumpAction').click()
        assert page.locator('#time').inner_text() == '1.500'
        assert not page.evaluate('document.documentElement.scrollWidth > innerWidth')
        page.screenshot(path=str(ROOT / 'results/workbench-preview.png'), full_page=True)

        # View 02: QNX 8.0 Kernel Trace (.kev) & Priority Inheritance
        page.locator('[data-view="kev"]').click()
        page.wait_for_timeout(150)
        assert page.locator('#prioTable tbody tr').count() >= 6
        assert page.locator('#liveMatrixTable tbody tr').count() == 12
        assert not page.evaluate('document.documentElement.scrollWidth > innerWidth')
        page.screenshot(path=str(ROOT / 'results/workbench-kev.png'), full_page=True)

        # View 03: Tier-0 (_RESMGR_FLAG_BEFORE) & Native IPC
        page.locator('[data-view="tier0"]').click()
        page.wait_for_timeout(150)
        assert page.locator('#tier0Table tbody tr').count() == 8
        assert page.locator('#nativeTable tbody tr').count() == 10
        assert not page.evaluate('document.documentElement.scrollWidth > innerWidth')
        page.screenshot(path=str(ROOT / 'results/workbench-tier0.png'), full_page=True)

        # View 04: Agentic MCP & Counterfactual Lab
        page.locator('[data-view="mcp"]').click()
        page.wait_for_timeout(150)
        page.locator('#cfAge').fill('60')
        assert 'PERMIT_ACTION' in page.locator('#cfVerdict').inner_text()
        page.locator('#cfCalB').select_option('19')
        assert 'INHIBIT_AND_SAFE_BRAKE' in page.locator('#cfVerdict').inner_text()
        assert not page.evaluate('document.documentElement.scrollWidth > innerWidth')
        page.screenshot(path=str(ROOT / 'results/workbench-mcp.png'), full_page=True)

        # Mobile responsive check on View 01
        page.locator('[data-view="lab"]').click()
        page.set_viewport_size({'width': 390, 'height': 844})
        page.wait_for_timeout(150)
        page.screenshot(path=str(ROOT / 'results/workbench-mobile.png'), full_page=True)
        assert not page.evaluate('document.documentElement.scrollWidth > innerWidth')

        assert not errors, errors
        report = {
            'kind': 'Actual Chromium browser verification',
            'status': 'PASS',
            'views_verified': ['lab', 'kev', 'tier0', 'mcp'],
            'scenarios': 5,
            'baseline_methods': 3,
            'playback': 'PASS',
            'viewports': [[1440, 960], [390, 844]],
            'page_errors': errors,
        }
        (ROOT / 'results/workbench-browser-validation.json').write_text(
            json.dumps(report, indent=2) + '\n', encoding='utf-8'
        )
        browser.close()
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
