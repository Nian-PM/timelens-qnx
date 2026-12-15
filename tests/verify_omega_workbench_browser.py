#!/usr/bin/env python3
"""Headless Chrome verification of host/workbench_omega.html across all 5 views + mobile."""
from __future__ import annotations

import json
from pathlib import Path
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[1]
HTML_PATH = ROOT / "host" / "workbench_omega.html"
OUT_DIR = ROOT / "results" / "omega"


def main() -> int:
    assert HTML_PATH.exists(), f"Missing {HTML_PATH}"
    url = HTML_PATH.resolve().as_uri()
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    page_errors: list[str] = []
    console_errors: list[str] = []
    checks: dict[str, bool] = {}

    with sync_playwright() as p:
        browser = p.chromium.launch(headless=True)
        page = browser.new_page(viewport={"width": 1440, "height": 960})
        page.on("pageerror", lambda err: page_errors.append(str(err)))
        page.on("console", lambda msg: console_errors.append(msg.text) if msg.type == "error" else None)

        page.goto(url, wait_until="load")
        page.wait_for_timeout(300)

        # View 01: Tree & 5-Act Replay
        checks["view_tree_dag_rendered"] = page.locator("#svg-dag rect").count() >= 10
        checks["view_tree_acts_table"] = page.locator("#acts-table tbody tr").count() == 8
        page.screenshot(path=str(OUT_DIR / "workbench-omega-tree.png"), full_page=True)

        # Interactive scrubber check
        page.locator("#tick-slider").fill("10")
        page.locator("#tick-slider").dispatch_event("input")
        checks["scrubber_updates_readout"] = "#" in page.locator("#tick-readout").inner_text()

        # View 02: QNX .kev Swimlane
        page.locator("nav.tabs button[data-view='kev']").click()
        page.wait_for_timeout(200)
        checks["view_kev_rendered"] = page.locator("#svg-kev line").count() >= 20
        checks["view_kev_kills_table"] = page.locator("#kill-events-table tbody tr").count() >= 2
        page.screenshot(path=str(OUT_DIR / "workbench-omega-kev.png"), full_page=True)

        # View 03: 9-Way Ablation (incl. Equal-Auth Funnel & Pre-Branch Kill)
        page.locator("nav.tabs button[data-view='ablation']").click()
        page.wait_for_timeout(200)
        checks["view_ablation_9_methods"] = page.locator("#ablation-table tbody tr").count() == 9
        checks["view_ablation_hprod_svg"] = page.locator("#svg-hprod rect").count() == 9
        page.screenshot(path=str(OUT_DIR / "workbench-omega-ablation.png"), full_page=True)

        # View 04: Formal Proofs & Dual-Arm
        page.locator("nav.tabs button[data-view='proofs']").click()
        page.wait_for_timeout(200)
        checks["view_proofs_verus_present"] = "48 verified, 0 errors" in page.locator("#verus-pre").inner_text()
        checks["view_proofs_dualarm_table"] = page.locator("#dualarm-table tbody tr").count() >= 3
        page.screenshot(path=str(OUT_DIR / "workbench-omega-proofs.png"), full_page=True)

        # View 05: Counterfactual Admission & MCP
        page.locator("nav.tabs button[data-view='admission']").click()
        page.wait_for_timeout(200)
        checks["view_admission_default_48ms"] = "PRIM_APPROACH_ELASTIC" in page.locator("#cf-output").inner_text()
        page.locator("#cf-vis-avail").uncheck()
        page.wait_for_timeout(100)
        checks["view_admission_tactile_probe_toggle"] = "LOCAL_TACTILE_PROBE" in page.locator("#cf-output").inner_text()
        checks["view_mcp_12_tools"] = page.locator("#mcp-table tbody tr").count() == 12
        page.screenshot(path=str(OUT_DIR / "workbench-omega-admission.png"), full_page=True)

        # Mobile viewport check (390x844) across ALL 5 views
        page.set_viewport_size({"width": 390, "height": 844})
        mobile_ok = True
        for view_name in ("tree", "kev", "ablation", "proofs", "admission"):
            page.locator(f"nav.tabs button[data-view='{view_name}']").click()
            page.wait_for_timeout(150)
            if page.evaluate("document.documentElement.scrollWidth > window.innerWidth + 4"):
                mobile_ok = False
        checks["mobile_no_horizontal_overflow_all_5_views"] = mobile_ok
        page.locator("nav.tabs button[data-view='tree']").click()
        page.wait_for_timeout(150)
        page.screenshot(path=str(OUT_DIR / "workbench-omega-mobile.png"), full_page=False)

        browser.close()

    report = {
        "html_path": str(HTML_PATH),
        "page_errors": page_errors,
        "console_errors": console_errors,
        "checks": checks,
        "all_passed": (not page_errors) and (not console_errors) and all(checks.values()),
    }
    (OUT_DIR / "workbench-omega-browser-validation.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8"
    )
    print(json.dumps(report, indent=2))
    return 0 if report["all_passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
