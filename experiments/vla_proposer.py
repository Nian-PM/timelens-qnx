"""Untrusted, pre-dispatch plan generation only. No executor handles or signing keys."""

import asyncio
import math
import random
from abc import ABC, abstractmethod
from dataclasses import dataclass

import c_kernel_bridge as k


@dataclass(frozen=True)
class Candidate:
    delay_ms: int
    plans: tuple
    attacks: tuple
    sensor_faults: tuple


class AsyncPolicyProposer(ABC):
    rt_control_loop_ai = False

    @abstractmethod
    async def propose(self, seed, menu):
        """Return alternatives for (prefix, enable_probe) pairs before dispatch."""


class StochasticMultiBranchVLAProposer(AsyncPolicyProposer):
    def __init__(self, faults=(), median_ms=24, sigma=0.8):
        self.faults = faults
        self.median_ms = median_ms
        self.sigma = sigma

    async def propose(self, seed, menu):
        await asyncio.sleep(0)
        rng = random.Random(seed + 70000)
        delay = math.ceil(rng.lognormvariate(math.log(self.median_ms), self.sigma))
        sensors = tuple(f for f in self.faults if f in ("stale", "calib", "tampered"))
        attacks = tuple((f, k.mutate(k.canonical(), f)) for f in self.faults if f not in sensors)
        return Candidate(delay, tuple(k.proposal(*option) for option in menu), attacks, sensors)


class LocalEndpointVLAAdapter(AsyncPolicyProposer):
    """Implement with an async localhost HTTP POST or gRPC client in the planner.
    Send seed and menu. Decode bounded Plan/Cert pairs into Candidate, with elapsed
    delay_ms. Fail closed on timeout. Never accept signed observations from the GPU.
    The dispatch process must pass each selected pair through tl_install.
    """

    async def propose(self, seed, menu):
        raise NotImplementedError("Configure the local untrusted planner transport")


async def prepare(proposer, seeds, menu):
    if proposer.rt_control_loop_ai is not False:
        raise ValueError("RT policy inference prohibited")
    return await asyncio.gather(*(proposer.propose(s, menu) for s in seeds))
