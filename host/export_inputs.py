#!/usr/bin/env python3
"""Export independent sensor tapes for portable C logical-time closed loops.

The camera and conveyor in this model do not respond to gripper commands.
Reusing these EXOGENOUS inputs while recomputing gripper feedback is valid for
this particular model. Do not generalize this to eye-in-hand sensor replay.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
from experiments import Core, CONFIG, episode, ROOT

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("--seed",type=int,default=10000)
    ap.add_argument("--output",type=Path,default=ROOT/"results/input-tapes")
    args=ap.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    core=Core()
    manifest={"seed":args.seed,"environment":"exogenous sensor input for independent logical-time controller integration",
              "qnx_executed":False,"config":CONFIG,"files":[],"python_reference":[]}
    for scenario in CONFIG["scenarios"]:
        data=episode(core,args.seed,scenario,"timelens",export_inputs=True)
        tape=data.pop("input_tape")
        path=args.output/f"{scenario}.csv"
        with path.open("w",newline="") as f:
            w=csv.DictWriter(f,fieldnames=list(tape[0]))
            w.writeheader()
            w.writerows(tape)
        manifest["files"].append({"scenario":scenario,"file":path.name,"rows":len(tape),
                                   "sha256":hashlib.sha256(path.read_bytes()).hexdigest()})
        for method in CONFIG["methods"]:
            ref=data if method=="timelens" else episode(core,args.seed,scenario,method)
            manifest["python_reference"].append({k:v for k,v in ref.items() if k not in ("trace","witness")})
    (args.output/"manifest.json").write_text(json.dumps(manifest,indent=2)+"\n")
    print(f"Exported {len(manifest['files'])} exogenous tapes to {args.output}")

if __name__=="__main__":
    main()
