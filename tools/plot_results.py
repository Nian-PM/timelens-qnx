#!/usr/bin/env python3
"""Export publication-style figures from actual included simulation results."""
import json
from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

root=Path(__file__).resolve().parents[1]
r=json.loads((root/"results/experiment-results.json").read_text())
plt.rcParams.update({"font.family":"DejaVu Sans","font.size":10,"axes.spines.top":False,
                     "axes.spines.right":False,"axes.titleweight":"bold","axes.labelcolor":"#465158",
                     "text.color":"#1d292e","axes.edgecolor":"#cdd5d5","grid.color":"#e3e8e7"})
teal,red,amber="#178178","#d66a57","#d3a04e"
fig=plt.figure(figsize=(15,9),facecolor="#f8faf8")
grid=fig.add_gridspec(2,2,height_ratios=[1.2,1],hspace=.5,wspace=.22)
ax=fig.add_subplot(grid[0,:])
labels=["Clean inputs","Header rewritten","Mixed calibration","Unknown provenance","Unobserved slip"]
scenarios=r["config"]["scenarios"]
for j,m in enumerate(["header_alignment","timelens"]):
    rows=[next(x for x in r["summary"] if x["scenario"]==s and x["method"]==m) for s in scenarios]
    x=np.arange(5)+(j-.5)*.35
    hit=np.array([z["hits"] for z in rows])
    miss=np.array([z["misses"] for z in rows])
    block=np.array([z["blocked"] for z in rows])
    ax.bar(x,hit,.3,color=teal,label="Permitted close within 8 mm" if j==0 else None)
    ax.bar(x,miss,.3,bottom=hit,color=red,label="Permitted close missed" if j==0 else None)
    ax.bar(x,block,.3,bottom=hit+miss,color=amber,label="Close blocked (lost work)" if j==0 else None)
    for i,z in enumerate(rows):
        ax.text(x[i],-14,"Baseline" if j==0 else "TimeLens",ha="center",va="top",fontsize=9)
ax.set_xticks(range(5),labels)
ax.tick_params(axis="x",pad=32,length=0)
ax.set_ylim(0,r["config"]["trials_per_cell"]*1.16)
ax.set_ylabel("Episodes / 200 per method and scenario")
ax.set_title("Useful work, bad closes, and denied work are separate outcomes",loc="left",pad=18)
ax.legend(loc="upper center",bbox_to_anchor=(.5,1.02),ncol=3,frameon=False,fontsize=9)
ax.grid(axis="y",alpha=.5)
ax.set_axisbelow(True)

ax2=fig.add_subplot(grid[1,0])
for method,color,name in [("latest_pose",red,"Delayed image + current pose"),
                           ("header_alignment","#7186a0","Correct conventional alignment"),
                           ("timelens",teal,"TimeLens + same compensation")]:
    s=next(z for z in r["samples"] if z["scenario"]=="clean" and z["method"]==method)
    tr=[z for z in s["trace"] if z["t"]>=.8]
    ax2.plot([z["t"] for z in tr],[z["error_mm"] for z in tr],label=name,c=color,lw=2 if method!="timelens" else 1.3,
             linestyle="--" if method=="timelens" else "-")
ax2.axhspan(0,8,color=teal,alpha=.08)
ax2.axhline(8,c=teal,ls=":",lw=1)
ax2.set_ylim(0,80)
ax2.set_title("Clean data: compensation does the numerical work",loc="left",pad=14)
ax2.set_ylabel("Absolute tracking error / mm")
ax2.set_xlabel("Model time / s")
ax2.legend(frameon=False,fontsize=8,loc="upper right")
ax2.grid(alpha=.5)

ax3=fig.add_subplot(grid[1,1])
for method,color,name in [("header_alignment",red,"Header-only baseline"),("timelens",teal,"TimeLens")]:
    s=next(z for z in r["samples"] if z["scenario"]=="cache_retimestamp" and z["method"]==method)
    tr=[z for z in s["trace"] if z["t"]>=.8]
    ax3.plot([z["t"] for z in tr],[z["gripper"] for z in tr],label=name,c=color,lw=2)
ax3.plot([z["t"] for z in tr],[z["object"] for z in tr],c="#27353b",ls="--",label="Object truth (simulator only)")
ax3.axvspan(1,1.9,color=amber,alpha=.15)
ax3.axvline(1.5,color="#b9bfc0",ls=":")
ax3.set_title("Old cache: stop, miss a window, then recover",loc="left",pad=14)
ax3.set_xlabel("Model time / s")
ax3.set_ylabel("World position / m")
ax3.legend(frameon=False,fontsize=8)
ax3.grid(alpha=.5)

fig.suptitle("TimeLens  /  controlled experiment results",x=.06,y=.99,ha="left",fontsize=22,fontweight="bold")
fig.text(.06,.944,"4 methods × 5 scenarios × 200 controlled seeds · 4,000 runs · Host 1-D closed-loop simulation · QNX NOT run",fontsize=11,color="#657378")
fig.text(.06,.015,"A hit is an 8 mm horizontal model window, not a physical grasp. Blocked closes are not successes. Unobserved slip deliberately violates the motion model.",fontsize=9,color="#657378")
fig.subplots_adjust(left=.065,right=.98,top=.86,bottom=.08)
fig.savefig(root/"results/timelens-experiment-summary.png",dpi=160,facecolor=fig.get_facecolor())
fig.savefig(root/"results/timelens-experiment-summary.svg",facecolor=fig.get_facecolor())
print("Wrote experiment summary PNG and SVG")
