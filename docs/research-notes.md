# TimeLens: research, comparison design, and competition scope

Research checked on **15 December 2026, Asia/Shanghai**. This is a design review, not evidence that the QNX target implementation has run. Public project pages below are their authors' descriptions; their full implementations were not reproduced in this review.

## Decision

Keep **TimeLens for QNX**, enter **Developer Tooling & Host Tools**, and make the product about one inspectable incident: a robot acts on incompatible observations even though its individual jobs meet their deadlines. The differentiator should be the complete path from an action to its declared input objects, semantic checks, a corrected computation, and a new closed-loop run.

Historical coordinate transforms, message synchronization, data-age analysis, causal tracing, and runtime guards all have substantial prior art. A claim of inventing any of them would weaken the submission. The valuable integration is preserving source observations through caching and republishing, distinguishing observation time from represented state time, checking configuration identity, and exposing all of that through QNX-native instrumentation and an action-centered workbench.

## Official competition facts

The following is a concise paraphrase of the [official rules](https://qnx.devpost.com/rules), checked against the [schedule](https://qnx.devpost.com/details/dates) and [homepage](https://qnx.devpost.com/):

- Submission closes **15 December 2026, 14:00 EST**, or **16 December 2026, 03:00 Beijing time**. The rules do not permit substantive submission changes after closure.
- Individuals aged 18+ may enter. Mainland China is not among the explicitly named excluded jurisdictions; the broader legal-eligibility conditions still apply. A mainland bank payout route was not tested.
- Select one category. Target software and host tools supporting QNX 8.0 are eligible; the repository must demonstrate a real QNX connection.
- Provide a public GitHub/GitLab/Bitbucket repository, visible open-source license, reproducible build/run instructions, description, and public YouTube demonstration **under three minutes**. Materials need English or English translations.
- Four criteria have equal weight: implementation, design, impact, and innovation/AI creativity. Ties compare implementation first.
- A project can receive one Overall prize, one Bonus prize, and Community Choice. Grand Prize is **$10,000**; each Bonus is **$3,500**. Grand Prize and category prizes do not stack.

Three official clarifications remove avoidable uncertainty:

- QNX's John Hanam explicitly permits AI coding assistants in the [AI-assistance forum thread](https://qnx.devpost.com/forum_topics/46141-are-ai-coding-assistants-allowed-when-building-a-submission). The judging criterion does not mean adding a chatbot automatically earns credit.
- The [non-commercial-license clarification](https://qnx.devpost.com/forum_topics/45845-is-the-qnx-everywhere-non-commercial-license-compatible-with-receiving-a-hackathon-cash-prize) permits publishing an open-source submission and accepting QNX prize money.
- The [measurement-publication discussion](https://qnx.devpost.com/forum_topics/45882-can-hackathon-entries-publish-latency-measurements-made-on-qnx-8-0) permits results about entrants' own software, including fault-injection counts and application execution measurements. Keep TimeLens results about its own code and declared workload; do not recast them as comparative benchmarks of QNX's RTOS or middleware.

## What already exists

| Existing work | Verified capability | Consequence for TimeLens |
|---|---|---|
| [QNX System Profiler](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.ide.userguide/topic/sysprofiler_tool.html) | Reads kernel-event `.kev` traces and shows thread activity, ordering, and client/server runtimes. | A second CPU timeline is not the core contribution. Add application object dependencies and semantic verdicts, with links back to the existing trace. |
| [ROS 2 message_filters](https://github.com/ros2/message_filters/blob/rolling/doc/index.rst) | Exact/approximate policies match message timestamps; cache support retains message histories. | Do not claim ROS cannot synchronize sensors. A changed header can lose original timing information unless an application separately preserves it. |
| [tf2 advanced time-travel tutorial](https://github.com/ros2/ros2_documentation/blob/rolling/source/ROS-Framework/client-libraries/Working-with-Client-Libraries/Tf2/Time-Travel-With-Tf2-Cpp.rst) and [implementation](https://github.com/ros2/geometry2/blob/rolling/tf2/src/buffer_core.cpp) | Uses distinct source and target times through a fixed reference frame. | Historical pose lookup and two-time coordinate transforms must be treated as established techniques. |
| [Bédard et al., Message Flow Analysis with Complex Causal Links for Distributed ROS 2 Systems](https://arxiv.org/abs/2204.10208) | Analyzes one-to-many and many-to-many message causality; user annotations represent indirect dependencies. | Explicit lineage and user annotations are established. TimeLens must explain the extra workflow and supported QNX integration. |
| [Günzel et al., ECRTS 2023](https://drops.dagstuhl.de/entities/document/10.4230/LIPIcs.ECRTS.2023.10) | Studies propagation constraints, maximum reaction time, and maximum data age across cause-effect chains. | Meeting each task deadline does not settle data-propagation constraints; this is a known systems distinction, made tangible by the demo. |
| [NASA, A Formal Verification Framework for Runtime Assurance](https://ntrs.nasa.gov/citations/20230017350) | Formalizes a Simplex-style switch from an untrusted controller to a trusted controller. | A fallback control mode is not novel by itself, and a local predicate is not a proof of whole-machine safety. |

There is a concrete QNX integration opportunity: the current upstream [ros2_tracing README](https://github.com/ros2/ros2_tracing) says its supported tracer is LTTng and consequently its supported platform is Linux. Meanwhile, [QNX's ROS 2 Jazzy port instructions](https://github.com/qnx-ports/build-files/blob/main/ports/ros2/ros2-jazzy/README.md) cover SDP 7.1/8.0. That supports investigating a native QNX tracing route. It does **not** prove there are no other commercial or research tools that solve the problem.

## Competition comparison

The official [project gallery](https://qnx.devpost.com/project-gallery) was not yet published when checked. Therefore neither a full competitor census nor a defensible probability of winning is available.

The following independently opened author pages show that the generic tooling territory is already occupied:

- [Chronoscope](https://devpost.com/software/chronoscope-prove-qnx-real-time-deadlines-on-the-target) describes response-time analysis, generated/running QNX tasks, trace verification, cause-effect chain data age, and a CI gate.
- [FaultLab](https://devpost.com/software/faultlab-gulfe5) describes fault injection at native QNX IPC boundaries, bounded waits, recovery tests, platform-stall attribution, and replayable reports.
- [BlinkFlow](https://devpost.com/software/blinkflow-for-qnx) describes a host debugging loop that connects simulated-robot video, logs, code changes, and reruns with the controller on QNX.

These are author claims, not independently measured results. They are sufficient to reject a weak positioning such as “a timeline with an AI assistant.” TimeLens should concentrate on **which physical observations an action actually declared as inputs, whether those observations were semantically compatible, and whether a corrected derivation improved the physical outcome**.

## Fair baselines

Use the same camera trajectory, physical model, sensor noise, controller limits, initial state, and external disturbance seed across implementations. After a controller changes an action, recompute future sensor measurements from its own resulting plant state. Reusing a fixed sensory recording answers a replay question, not a closed-loop performance question.

| Baseline | Purpose | Expected interpretation |
|---|---|---|
| Latest pose with delayed image | Explain a common integration error visually. | It is an intentionally incorrect baseline, not the strongest competing technique. |
| Preserved capture timestamp, historical pose, identical prediction model | Represent a correctly implemented conventional solution. | On clean input it should perform comparably to TimeLens. Any large advantage needs investigation. |
| Header-only age/synchronization after a cache republisher rewrites that header | Expose what information this interface has lost. | Failure is an application metadata-contract failure, not evidence that ROS is intrinsically incapable. |
| Original observation metadata preserved through the same cache, plus semantic checks | Measure the value added by TimeLens's object contract. | Reject stale or incompatible derivations without unnecessarily blocking clean work. |

The fault injector must not tell the detector that a fault happened. In particular, do not set a “stale” or “retimestamped” flag solely because the experiment scheduled that fault and then count checking the flag as detection. Let the cache retain the immutable source metadata while the ordinary publication header changes, and derive the result from observed metadata. Likewise, generating fresh provenance for an old payload is outside the protection of a cooperative SDK unless a separate trusted binding mechanism detects it.

Record both useful task completion and wrongful acceptance/rejection. A policy that blocks every action can have no bad executions while being useless. Report invalid experiments, lost evidence, unknown provenance, and failed target runs rather than silently dropping them from the denominator.

The proposed simple scene uses an independently moving inspection camera and a separate gripper axis, expressed in one world coordinate frame. This avoids hidden eye-in-hand feedback assumptions. In a one-dimensional constant-speed example, the uncompensated position error is approximately `(v_camera - v_object) * image_delay`; the exact value should come from the configured model. The earlier attachments' 98 mm example is not implied by their stated same-direction speeds of 1.0 and 0.3 m/s and 55 ms delay.

## Evidence of reuse

A second program written for this same demonstration is a **second example**, not independent external validation. A zero-modification legacy I/O wrapper can demonstrate envelope monitoring, but it cannot establish which internal cached object produced an output.

Before claiming external reuse:

1. Choose an existing independently maintained pipeline; record its repository URL, license, and immutable commit.
2. Publish the adapter patch and the exact number and location of integration changes.
3. Run the original clean implementation before enabling TimeLens. Preserve its capture stamps and normal transforms.
4. Inject the cache/configuration fault in a clearly labeled adapter. Do not describe an injected fault as an upstream bug.
5. Reuse the same unmodified TimeLens checker and event schema. If special-case detector code is needed, report it.
6. Have someone who did not write the adapter follow the setup instructions. Agent review alone is not user adoption.

Useful candidates include an existing ROS image-processing or sensor-fusion example, but choosing and executing that integration is unfinished work until its actual source and target behavior have been examined. Do not add a placeholder “independent integration passed” badge.

## A serious alternative and why it is not selected

An alternative is a narrowly scoped **transactional calibration service for QNX**: update camera extrinsics and related configuration as a coherent epoch, let in-flight work finish with the old epoch, and prevent a final action from mixing epochs. Its central result would be uninterrupted valid operation across a configuration change, rather than merely rejecting an incompatible action.

| Consideration | Transactional calibration service | TimeLens |
|---|---|---|
| Native systems depth | Coherent publication, bounded retention, generation handling, process failure during commit. | Object metadata, native IPC, application/kernel trace correlation, execution checks. |
| Three-minute explanation | Requires explaining versioned configuration and in-flight work. | A misplaced target and its observation times are visually immediate. |
| Reuse evidence | Needs an actual calibration-update consumer. | Needs an actual multi-stage consumer; the same challenge remains. |
| Scope risk | Strong temptation to promise general transactional or live-upgrade safety. | Strong temptation to promise arbitrary causal inference or universal safe control. |
| Relation to current work | Requires changing the main project objective. | Already supported by the strongest existing experiments and user materials. |

I would choose the calibration service instead only if there were already an independently usable calibration pipeline to integrate and a validated live-update requirement. With the present evidence, TimeLens is the better product bet. The calibration problem remains a useful adversarial test; a full transaction engine is unnecessary for the first complete product.

## Scope that increases quality

Prioritize one complete native run, a small explicit object contract, a compact inspector, a reproducible incident bundle, and an accurate tutorial. Keep the initially supported domain explicit: one target, one clock domain, bounded dependency summaries, and a clearly specified physical model.

Keep a simulated/recorded-data label visible in the workbench. Mark native QNX compilation, native execution, host simulation, and physical-hardware evidence separately. A Python simulation can establish model behavior and regression expectations; it cannot establish QNX scheduling measurements or production control safety.

An optional AI integration should consume the same structured evidence and produce explanations or candidate changes. It should not determine the gate verdict, invent missing parents, or turn the absence of a failure in a small test set into a proof. The strongest final video is a continuous, reproducible workflow rather than a catalogue of APIs or planned modules.

