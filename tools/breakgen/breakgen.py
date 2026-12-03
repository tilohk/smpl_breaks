#!/usr/bin/env python3
"""smpl_breaks break generator.

Synthesises every drum hit from scratch (no samples), sequences it with a
style-driven probabilistic pattern generator and renders finished breakbeat
loops plus a JSON sidecar with tempo, bars and exact hit onsets (used later
for perfect slicing in the plugin). Because nothing here is sampled, the
output is free of third-party rights.

Realism comes from three layers of variation:
  * kit level   - every loop draws a kick/snare/hat model (tuning, damping,
                  wires, beater...), a drummer (timing feel, dynamics) and a
                  recording chain (room, EQ, varispeed, lo-fi character);
  * hit level   - modal drum synthesis where strike position, mode balance,
                  decay, pitch bend, wire buzz, hat openness, rimshots and
                  shank/tip hits change on every single hit;
  * kit bleed   - kick and toms rattle the snare wires, everything goes
                  through the same room.

    python breakgen.py --preview --out ../../preview
    python breakgen.py --count 100 --seed 1 --format flac --out ../../assets/factory
"""
import argparse
import json
from pathlib import Path

import numpy as np
from scipy import signal
from scipy.io import wavfile

try:
    import soundfile  # FLAC output (pip install soundfile)
except ImportError:  # WAV output still works without it
    soundfile = None

SR = 44100


# ----------------------------------------------------------------------------- dsp helpers
def _sos(kind, f, order=2):
    return signal.butter(order, f, kind, fs=SR, output="sos")


def lp(x, f, order=2):
    return signal.sosfilt(_sos("lowpass", min(f, SR * 0.45), order), x, axis=0)


def hp(x, f, order=2):
    return signal.sosfilt(_sos("highpass", f, order), x, axis=0)


def bp(x, lo, hi, order=2):
    return signal.sosfilt(_sos("bandpass", [lo, min(hi, SR * 0.45)], order), x, axis=0)


def peq(x, f, gain_db, q):
    """RBJ peaking EQ."""
    A = 10 ** (gain_db / 40)
    w = 2 * np.pi * f / SR
    al = np.sin(w) / (2 * q)
    b = [1 + al * A, -2 * np.cos(w), 1 - al * A]
    a = [1 + al / A, -2 * np.cos(w), 1 - al / A]
    return signal.lfilter(b, a, x, axis=0)


def t_axis(seconds):
    return np.arange(int(seconds * SR)) / SR


def decay(t, tau):
    return np.exp(-t / tau)


# Ideal circular membrane mode ratios.
MEMBRANE = np.array([1.0, 1.594, 2.136, 2.296, 2.653, 2.918, 3.156, 3.501])


def modal(t, f0, amps, decays, bend, bend_tau, rng, jitter=0.3):
    """Sum of decaying membrane modes. `bend` is the initial pitch rise (tension
    modulation) that relaxes with `bend_tau`. Each mode's level is jittered per hit."""
    out = np.zeros_like(t)
    warp = t + bend * bend_tau * (1 - np.exp(-t / bend_tau))
    for r, a, d in zip(MEMBRANE, amps, decays):
        if a <= 0:
            continue
        a = a * rng.lognormal(0, jitter)
        f = f0 * r * rng.uniform(0.995, 1.005)
        out += a * np.sin(2 * np.pi * f * warp) * decay(t, d * rng.uniform(0.85, 1.15))
    return out


def _metal(t, base, rng):
    ratios = np.array([1.0, 1.342, 1.2312, 1.6532, 1.9523, 2.1523])
    ph = rng.uniform(0, 2 * np.pi, len(ratios))
    return np.sign(np.sin(2 * np.pi * base * ratios[:, None] * t[None, :] + ph[:, None])).sum(0) / len(ratios)


# ----------------------------------------------------------------------------- kit models
KICK_MODELS = {
    "round":   dict(f0=(50, 62), bend=(.5, 1.0), decay=(.22, .38), modes=(.25, .5), mdec=(.04, .09), beater="felt", click=(.2, .5), drive=(1.2, 2)),
    "punch":   dict(f0=(56, 72), bend=(1.0, 2.0), decay=(.11, .2), modes=(.15, .35), mdec=(.02, .05), beater="plastic", click=(.4, .9), drive=(1.5, 3)),
    "boomy":   dict(f0=(42, 52), bend=(.3, .7), decay=(.4, .7), modes=(.3, .6), mdec=(.08, .16), beater="felt", click=(.1, .35), drive=(1, 1.6)),
    "dead":    dict(f0=(60, 85), bend=(.3, .8), decay=(.06, .12), modes=(.4, .8), mdec=(.02, .04), beater="felt", click=(.3, .6), drive=(1.5, 2.5)),
    "machine": dict(f0=(45, 58), bend=(1.5, 3.0), decay=(.25, .6), modes=(0, 0), mdec=(.01, .01), beater="plastic", click=(.1, .4), drive=(1, 2)),
}
SNARE_MODELS = {
    "funk":    dict(f0=(185, 235), ring=(.3, .6), rdec=(.04, .08), wire=(.8, 1.2), wdec=(.13, .22), wlo=(700, 1200), whi=(6000, 9000), crack=(.3, .6)),
    "fat":     dict(f0=(135, 175), ring=(.5, .9), rdec=(.06, .12), wire=(.7, 1.1), wdec=(.2, .34), wlo=(400, 800), whi=(4000, 6000), crack=(.1, .3)),
    "piccolo": dict(f0=(270, 360), ring=(.3, .5), rdec=(.03, .06), wire=(.9, 1.3), wdec=(.09, .15), wlo=(1500, 2500), whi=(9000, 12000), crack=(.5, .9)),
    "dead":    dict(f0=(160, 210), ring=(.1, .25), rdec=(.015, .03), wire=(.5, .9), wdec=(.07, .12), wlo=(500, 900), whi=(3000, 4800), crack=(.1, .3)),
    "ringy":   dict(f0=(190, 260), ring=(.7, 1.1), rdec=(.12, .3), wire=(.5, .9), wdec=(.12, .2), wlo=(800, 1400), whi=(6000, 9000), crack=(.2, .5)),
    "machine": dict(f0=(170, 230), ring=(.1, .2), rdec=(.03, .05), wire=(1.0, 1.4), wdec=(.1, .2), wlo=(300, 600), whi=(9000, 14000), crack=(0, .1)),
}
HAT_MODELS = {
    "thin":   dict(base=(400, 520), metal=(.4, .6), hpf=(7500, 9500), lpf=(12000, 16000), cdec=(.02, .04)),
    "dark":   dict(base=(260, 340), metal=(.25, .45), hpf=(4500, 6500), lpf=(7000, 9500), cdec=(.03, .06)),
    "trashy": dict(base=(300, 420), metal=(.6, .9), hpf=(3500, 5500), lpf=(9000, 13000), cdec=(.04, .08)),
    "tight":  dict(base=(350, 480), metal=(.3, .5), hpf=(8000, 10000), lpf=(13000, 17000), cdec=(.012, .025)),
}


def _draw(spec, rng):
    return {k: (float(rng.uniform(*v)) if isinstance(v, tuple) else v) for k, v in spec.items()}


def make_kit(rng, kick=None, snare=None, hat=None):
    kick = kick or str(rng.choice(list(KICK_MODELS)))
    snare = snare or str(rng.choice(list(SNARE_MODELS)))
    hat = hat or str(rng.choice(list(HAT_MODELS)))
    u = lambda a, b: float(rng.uniform(a, b))
    return {
        "kick": {"model": kick, **_draw(KICK_MODELS[kick], rng)},
        "snare": {"model": snare, "crackf": u(900, 1900), **_draw(SNARE_MODELS[snare], rng)},
        "hat": {"model": hat, **_draw(HAT_MODELS[hat], rng)},
        "ride": {"base": u(500, 900), "decay": u(.5, 1.4), "bell": u(600, 1100), "bell_amt": u(.05, .3)},
        "tom": {"hi": u(150, 220), "lo": u(85, 130), "decay": u(.15, .45)},
        "drummer": {
            "tight_ms": u(2, 9),          # random timing spread
            "snare_lag_ms": u(-2, 14),    # laid-back backbeat
            "hat_push_ms": u(-8, 4),
            "kick_ms": u(-4, 4),
            "wobble_ms": u(0, 6),         # slow tempo drift across the loop
            "dyn": u(.08, .2),            # velocity spread
            "hat_accent": str(rng.choice(["down", "off", "even", "wave"])),
            "flam": u(0, .2),
        },
        "room": {"size": u(.2, .95), "mix": u(.05, .4), "width": u(0, 1), "buzz": u(.02, .14)},
        "chain": {
            "eq": [(u(80, 7000), u(-6, 6), u(.6, 2.2)) for _ in range(3)],
            "varispeed": u(.94, 1.07),
        },
    }


# ----------------------------------------------------------------------------- drums
def drum_kick(k, vel, rng):
    p = k["kick"]
    t = t_axis(p["decay"] * 5)
    f0 = p["f0"] * rng.uniform(.985, 1.015)
    bend = p["bend"] * (.6 + .6 * vel) * rng.uniform(.85, 1.15)
    fund = modal(t, f0, [1], [p["decay"]], bend, .025, rng, .05)
    m = p["modes"]
    over = modal(t, f0, [0] + [m * a for a in (.6, .45, .3, .25, .2)], [p["mdec"]] * 6, bend * .5, .02, rng, .35)
    n = rng.standard_normal(len(t))
    if p["beater"] == "felt":
        click = lp(n, rng.uniform(1500, 3500)) * decay(t, .006)
    else:
        click = hp(n, rng.uniform(2500, 5000)) * decay(t, .0025)
    x = fund + over + click * p["click"] * rng.lognormal(0, .25) * (.5 + vel)
    x = np.tanh(p["drive"] * x) / np.tanh(p["drive"])
    return lp(x, 1200 + 9000 * vel ** 1.5)


def drum_snare(k, vel, rng):
    p = k["snare"]
    t = t_axis(.7)
    n = len(t)
    strike = rng.uniform(0, 1)  # 0 = centre (fat), 1 = edge (ringy, thin)
    bend = .15 * vel * rng.uniform(.7, 1.3)
    amps = [1 - .5 * strike] + [p["ring"] * a * (.6 + strike) for a in (.8, .6, .5, .35, .3, .2)]
    body = modal(t, p["f0"] * rng.uniform(.99, 1.01), amps, [p["rdec"] * 1.3] + [p["rdec"]] * 6, bend, .012, rng, .3)
    ghost = vel < .45
    wd = p["wdec"] * rng.uniform(.8, 1.2) * (.6 if ghost else 1)
    wenv = (1 - np.exp(-t / .0015)) * decay(t, wd)
    wires = bp(rng.standard_normal(n), p["wlo"] * rng.uniform(.85, 1.15), p["whi"] * rng.uniform(.85, 1.15)) * wenv
    x = .8 * body + p["wire"] * rng.lognormal(0, .2) * (1.3 if ghost else 1) * wires
    if not ghost and rng.random() < p["crack"] * vel:  # rimshot crack
        x += (np.sin(2 * np.pi * p["crackf"] * rng.uniform(.98, 1.02) * t) * decay(t, .012)
              + hp(rng.standard_normal(n), 3000) * decay(t, .004)) * rng.uniform(.4, .9)
    x += hp(rng.standard_normal(n), 4000) * decay(t, .003) * .5 * vel  # stick
    return lp(x, 1800 + vel ** 1.3 * p["whi"])


def drum_buzz(k, vel, rng):
    """Snare wires rattling sympathetically when the kick or a tom is hit."""
    p = k["snare"]
    t = t_axis(.4)
    env = (1 - np.exp(-t / .008)) * decay(t, p["wdec"] * .8)
    return bp(rng.standard_normal(len(t)), p["wlo"], p["whi"] * .7) * env


def drum_hat(k, vel, rng, open_=False):
    p = k["hat"]
    openness = rng.uniform(.6, 1) if open_ else rng.beta(1.2, 6)  # mostly closed, sometimes loose
    dec = p["cdec"] * (1 + openness * 12) * rng.uniform(.85, 1.15)
    t = t_axis(dec * 5 + .01)
    shank = rng.random() < .15  # shank hit: louder, lower, chunkier
    x = p["metal"] * _metal(t, p["base"] * rng.uniform(.98, 1.02), rng) + (1 - p["metal"]) * rng.standard_normal(len(t))
    x = hp(x, p["hpf"] * (.7 if shank else 1) * rng.uniform(.9, 1.1), order=4) * decay(t, dec)
    x += hp(rng.standard_normal(len(t)), 9000) * decay(t, .002) * rng.uniform(.2, .6)  # stick tick
    return lp(x, p["lpf"] * (.6 + .4 * vel) * rng.uniform(.85, 1.1)) * (1.3 if shank else 1)


def drum_ride(k, vel, rng):
    p = k["ride"]
    t = t_axis(p["decay"] * 3)
    bell_hit = rng.random() < .15
    x = .5 * _metal(t, p["base"] * rng.uniform(.99, 1.01), rng) + .35 * rng.standard_normal(len(t))
    x = bp(x, rng.uniform(2500, 3500), 11000) * decay(t, p["decay"] * rng.uniform(.85, 1.15))
    bell = (np.sin(2 * np.pi * p["bell"] * t) + .6 * np.sin(2 * np.pi * p["bell"] * 1.49 * t)) * decay(t, .25)
    x += bell * p["bell_amt"] * (4 if bell_hit else 1) * rng.lognormal(0, .3)
    x += hp(rng.standard_normal(len(t)), 5000) * decay(t, .004) * rng.uniform(.3, .8)
    return x


def _tom(k, f, vel, rng):
    p = k["tom"]
    t = t_axis(p["decay"] * 5)
    amps = [1, .5, .35, .25, .15]
    x = modal(t, f * rng.uniform(.99, 1.01), amps, [p["decay"]] + [p["decay"] * .5] * 4, .3 * vel, .03, rng, .25)
    x += lp(rng.standard_normal(len(t)), 3000) * decay(t, .008) * .4
    return np.tanh(1.4 * x)


def drum_rim(k, vel, rng):
    t = t_axis(.12)
    x = np.sin(2 * np.pi * rng.uniform(760, 880) * t) * decay(t, rng.uniform(.008, .016))
    x += bp(rng.standard_normal(len(t)), 1800, 6000) * decay(t, .006)
    return x


# name: (synth, gain, base pan)
DRUMS = {
    "kick": (drum_kick, 1.0, 0.0),
    "snare": (drum_snare, 0.8, 0.05),
    "hat": (drum_hat, 0.33, 0.35),
    "ohat": (lambda k, v, r: drum_hat(k, v, r, True), 0.3, 0.35),
    "ride": (drum_ride, 0.28, -0.4),
    "rim": (drum_rim, 0.45, 0.05),
    "tom_hi": (lambda k, v, r: _tom(k, k["tom"]["hi"], v, r), 0.7, -0.2),
    "tom_lo": (lambda k, v, r: _tom(k, k["tom"]["lo"], v, r), 0.75, -0.45),
    "buzz": (drum_buzz, 1.0, 0.05),
}


# ----------------------------------------------------------------------------- styles / patterns
STYLES = {
    # classic funk-break feel: ghosty snare, 8th hats with lifts
    "funk": dict(bpm=(92, 108), swing=(0.05, 0.14), bars=2,
                 kick=[1, 0, .35, .1, 0, 0, .25, .2, .1, 0, .6, .3, 0, .1, .2, .15],
                 snare=[4, 12], offsnare=0.0, ghost=.28, hats="8", hat16=.25, open=.35,
                 ride=0.0, roll=.05, rim=0.0, chaos=0.0, mutate=.2),
    # edited jungle break: busy ghosts, rolls, 32nd snare runs
    "jungle": dict(bpm=(160, 176), swing=(0.0, 0.06), bars=2,
                   kick=[1, 0, .2, 0, 0, 0, .1, 0, 0, .25, .8, .3, 0, 0, .1, 0],
                   snare=[4, 12], offsnare=.25, ghost=.42, hats="8", hat16=.35, open=.2,
                   ride=.3, roll=.35, rim=.05, chaos=0.05, mutate=.35),
    # skippy broken / 2-step
    "broken": dict(bpm=(128, 138), swing=(0.14, 0.26), bars=2,
                   kick=[1, 0, 0, .4, 0, 0, .15, .55, 0, .2, .5, .1, 0, 0, .3, .2],
                   snare=[4, 12], offsnare=.3, ghost=.2, hats="16", hat16=.8, open=.15,
                   ride=0.0, roll=.1, rim=.3, chaos=0.0, mutate=.25),
    # half-time, heavy and sparse
    "halftime": dict(bpm=(80, 88), swing=(0.0, 0.1), bars=2,
                     kick=[1, 0, 0, .3, 0, 0, .2, 0, 0, 0, .35, .25, 0, .1, 0, 0],
                     snare=[8], offsnare=.1, ghost=.15, hats="8", hat16=.2, open=.1,
                     ride=.5, roll=.15, rim=.15, chaos=0.0, mutate=.2),
    # drill'n'bass / IDM: rolls everywhere, displaced hits
    "idm": dict(bpm=(140, 165), swing=(0.0, 0.0), bars=2,
                kick=[1, .15, .3, .2, .1, .25, .2, .3, .2, .25, .4, .3, .15, .3, .2, .35],
                snare=[4, 12], offsnare=.35, ghost=.35, hats="16", hat16=.6, open=.15,
                ride=.15, roll=.55, rim=.4, chaos=.35, mutate=.5),
}


def hat_level(s, accent, rng):
    on4, on8 = s % 4 == 0, s % 2 == 0
    if accent == "down":
        acc = 1.0 if on4 else (.75 if on8 else .5)
    elif accent == "off":
        acc = .7 if on4 else (1.0 if on8 else .5)
    elif accent == "even":
        acc = .85 if on8 else .7
    else:  # wave: dynamics swell over the beat
        acc = .6 + .4 * abs(np.sin(np.pi * (s % 8) / 8 + .3))
    return acc * rng.uniform(.75, 1.0)


def gen_bar(st, rng, accent):
    """One bar as a list of (step: float in 16ths, drum, velocity)."""
    ev = []
    snare_steps = set(st["snare"])
    for s, p in enumerate(st["kick"]):
        if rng.random() < p and s not in snare_steps:
            ev.append((s, "kick", 1.0 if s % 4 == 0 else rng.uniform(.6, .95)))
    for s in st["snare"]:
        ev.append((s, "snare", rng.uniform(.68, .95)))
    for s in (7, 9, 14, 15):
        if rng.random() < st["offsnare"] / 2:
            ev.append((s, "snare", rng.uniform(.55, .9)))
    for s in range(16):
        if s not in snare_steps and rng.random() < st["ghost"]:
            ev.append((s, "snare", rng.uniform(.08, .38)))
        if rng.random() < st["roll"] / 4:  # 32nd roll on this step
            for i in range(rng.integers(2, 5)):
                ev.append((s + i * 0.5, "snare", rng.uniform(.15, .55)))
        if rng.random() < st["rim"] / 4:
            ev.append((s + (0.5 if rng.random() < .3 else 0), "rim", rng.uniform(.4, .9)))
    use_ride = rng.random() < st["ride"]
    open_at = {s for s in (2, 6, 10, 14) if rng.random() < st["open"]}
    for s in range(16):
        on8 = s % 2 == 0
        if not (on8 or st["hats"] == "16" or rng.random() < st["hat16"]):
            continue
        if st["hats"] == "16" and not on8 and rng.random() > st["hat16"]:
            continue
        v = hat_level(s, accent, rng)
        if use_ride:
            if on8:
                ev.append((s, "ride", v))
        elif rng.random() > .04:  # the odd dropped hat
            ev.append((s, "ohat" if s in open_at else "hat", v))
    if st["chaos"]:  # displace some hits by a 32nd
        ev = [(s + (rng.choice([-.5, .5]) if rng.random() < st["chaos"] * .3 else 0), d, v) for s, d, v in ev]
    return ev


def gen_fill(rng, start):
    ev = []
    step = float(rng.choice([1, .5]))
    toms = rng.random() < .55
    steps = np.arange(start, 16, step)
    for i, s in enumerate(steps):
        frac = i / max(1, len(steps) - 1)
        if toms:
            d = "snare" if frac < .34 else ("tom_hi" if frac < .67 else "tom_lo")
        else:
            d = "snare"
        ev.append((float(s), d, rng.uniform(.4, .7) + .3 * frac))
    return ev


def gen_pattern(st, rng, bars, accent):
    base = gen_bar(st, rng, accent)
    pattern = []
    for b in range(bars):
        bar = base
        if b > 0:  # vary: replace a share of the non-backbeat hits with a fresh bar's
            fresh = gen_bar(st, rng, accent)
            keep = [e for e in base if (e[1] == "snare" and e[0] in st["snare"]) or rng.random() > st["mutate"]]
            add = [e for e in fresh if rng.random() < st["mutate"] and not (e[1] == "snare" and e[0] in st["snare"])]
            bar = keep + add
        if b == bars - 1 and rng.random() < .55:  # end fill
            start = int(rng.choice([12, 13, 14]))
            bar = [e for e in bar if e[0] < start or e[1] in ("hat", "ride")] + gen_fill(rng, start)
        pattern += [(s + 16 * b, d, v) for s, d, v in bar]
    return sorted(pattern, key=lambda e: e[0])


# ----------------------------------------------------------------------------- render
def room_ir(k, rng):
    size = k["room"]["size"]
    t = t_axis(0.15 + size)
    ir = rng.standard_normal(len(t)) * decay(t, size / 6)
    ir = lp(ir, 5000 + 3000 * (1 - size))
    ir[: int(0.008 * SR)] = 0  # pre-delay
    return ir / np.sqrt((ir ** 2).sum())


def bus_comp(x, thr_db=-14, ratio=3.0):
    lvl = np.abs(x).max(axis=1)
    b, a = [0.0015], [1, -(1 - 0.0015)]  # ~15 ms smoothing
    env = signal.lfilter(b, a, lvl) * 1.6
    thr = 10 ** (thr_db / 20)
    g = np.where(env > thr, (env / thr) ** (1 / ratio - 1), 1.0)
    return x * g[:, None]


CHARACTERS = ("clean", "tape", "dusty", "sp")


def character(x, kind, rng):
    if kind in ("tape", "dusty", "sp"):
        x = np.tanh(x * rng.uniform(1.4, 2.4)) / np.tanh(1.0)
        x = lp(x, rng.uniform(9000, 13000))
    if kind == "dusty":
        x = bp(x, rng.uniform(60, 110), rng.uniform(5500, 8000))
        x = x / (np.abs(x).max() + 1e-9)
        n = len(x)
        crackle = np.zeros(n)
        idx = rng.integers(0, n, int(n / SR * 25))
        crackle[idx] = rng.standard_normal(len(idx)) * rng.uniform(.01, .06, len(idx))
        crackle = hp(crackle, 1200)
        hiss = hp(rng.standard_normal(n), 3000) * 0.002
        x = x + (crackle + hiss)[:, None]
        x = 0.85 * x + 0.15 * x.mean(axis=1, keepdims=True)
    if kind == "sp":  # 12-bit / ~26 kHz sampler colour
        hold = int(round(SR / rng.uniform(22000, 27000)))
        x = np.repeat(x[::hold], hold, axis=0)[: len(x)]
        x = np.round(x * 2047) / 2047
        x = lp(x, 12000)
    return x


def render(pattern, kit, bpm, bars, swing, char, rng):
    step = 60.0 / bpm / 4
    loop_n = int(round(bars * 16 * step * SR))
    dr = kit["drummer"]
    width = kit["room"]["width"]
    offset_ms = {"snare": dr["snare_lag_ms"], "hat": dr["hat_push_ms"], "ohat": dr["hat_push_ms"],
                 "ride": dr["hat_push_ms"], "kick": dr["kick_ms"]}
    wob_phase = rng.uniform(0, 2 * np.pi)
    tail = int(2.0 * SR)
    dry = np.zeros((loop_n + tail, 2))
    onsets = []
    hat_times = [s for s, d, _ in pattern if d in ("hat", "ohat")]

    def place(hit, pos, pan):
        lg, rg = np.cos((pan + 1) * np.pi / 4), np.sin((pan + 1) * np.pi / 4)
        end = min(pos + len(hit), len(dry))
        dry[pos:end, 0] += hit[: end - pos] * lg
        dry[pos:end, 1] += hit[: end - pos] * rg

    for s, d, v in pattern:
        tsec = s * step + (swing * step if int(s) % 2 == 1 and s == int(s) else 0)
        tsec += (offset_ms.get(d, 0) + rng.normal(0, dr["tight_ms"])
                 + dr["wobble_ms"] * np.sin(2 * np.pi * s / (16 * bars) + wob_phase)) / 1000
        pos = int(tsec * SR) % loop_n
        v = float(np.clip(v * rng.lognormal(0, dr["dyn"]), .05, 1.0))
        fn, gain, pan = DRUMS[d]
        pan = pan * width + rng.uniform(-.04, .04)
        hit = fn(kit, v, rng) * gain * (v ** 1.4)
        if d == "ohat":  # choke on next hat
            nxt = [h for h in hat_times if h > s]
            if nxt:
                L = int((nxt[0] - s) * step * SR)
                if L < len(hit):
                    fade = min(220, L)
                    hit = hit[:L].copy()
                    hit[-fade:] *= np.linspace(1, 0, fade)
        if d == "snare" and v > .8 and rng.random() < dr["flam"]:
            g = int(rng.uniform(.012, .03) * SR)
            place(drum_snare(kit, .3, rng) * gain * .2, (pos - g) % loop_n, pan)
        if d in ("kick", "tom_hi", "tom_lo"):
            place(drum_buzz(kit, v, rng) * kit["room"]["buzz"] * v, pos, DRUMS["buzz"][2] * width)
        place(hit, pos, pan)
        onsets.append({"sample": pos, "drum": d, "vel": round(v, 3)})

    ir_a, ir_b = room_ir(kit, rng), room_ir(kit, rng)
    irs = (ir_a, 0.7 * ir_a + 0.3 * ir_b)  # partly correlated: room width without phasiness
    wet = np.stack([signal.fftconvolve(dry[:, c], irs[c])[: len(dry)] for c in (0, 1)], axis=1)
    mix = dry + wet * kit["room"]["mix"] * 1.5
    # wrap the tail onto the start so the loop is seamless
    out = mix[:loop_n].copy()
    out[:tail] += mix[loop_n:loop_n + tail][: len(out)]

    # post chain runs on two copies of the loop and keeps the second, so filter
    # and compressor state carry over the loop point (seamless).
    x = np.tile(out, (2, 1))
    x = hp(x, 30)
    for f, g, q in kit["chain"]["eq"]:
        x = peq(x, f, g, q)
    x = bus_comp(x / (np.abs(x).max() + 1e-9))
    x = character(x, char, rng)
    out = x[loop_n:]

    # varispeed like a turntable / sampler pitch: FFT resample keeps the loop seamless
    vs = kit["chain"]["varispeed"]
    new_n = int(round(loop_n / vs))
    out = signal.resample(out, new_n, axis=0)
    for o in onsets:
        o["sample"] = int(o["sample"] / vs)

    out = out / (np.abs(out).max() + 1e-9)
    rms = np.sqrt((out ** 2).mean())
    target = 10 ** (-15 / 20)
    if rms < target:  # sparse/slow loops: lift with a soft clipper so all loops sit at a similar level
        drive = min(target / rms, 4.0)
        out = np.tanh(out * drive) / np.tanh(drive)
    out = out / (np.abs(out).max() + 1e-9) * 10 ** (-1 / 20)
    return out, sorted(onsets, key=lambda o: o["sample"])


def make_break(idx, style, seed, char=None, models=None, four_bar_share=0.0):
    rng = np.random.default_rng(seed)
    st = STYLES[style]
    bpm = float(rng.uniform(*st["bpm"]))
    swing = float(rng.uniform(*st["swing"]))
    bars = 4 if rng.random() < four_bar_share else st["bars"]
    kit = make_kit(rng, **(models or {}))
    char = char or str(rng.choice(CHARACTERS))
    pattern = gen_pattern(st, rng, bars, kit["drummer"]["hat_accent"])
    audio, onsets = render(pattern, kit, bpm, bars, swing, char, rng)
    bpm_final = bpm * kit["chain"]["varispeed"]
    name = f"{idx:03d}_{style}_{round(bpm_final)}bpm"
    meta = dict(name=name, style=style, bpm=round(bpm_final, 3), bars=bars, swing=round(swing, 3), character=char,
                seed=seed, sample_rate=SR, length_samples=len(audio), kit=kit, onsets=onsets)
    return name, audio, meta


def write_wav(path, audio):
    wavfile.write(path, SR, (np.clip(audio, -1, 1) * 32767).astype(np.int16))


def write_audio(path_no_ext, audio, fmt):
    if fmt == "flac":
        if soundfile is None:
            raise SystemExit("FLAC output needs the soundfile package: pip install soundfile")
        soundfile.write(f"{path_no_ext}.flac", np.clip(audio, -1, 1), SR, subtype="PCM_16")
        return f"{Path(path_no_ext).name}.flac"
    write_wav(f"{path_no_ext}.wav", audio)
    return f"{Path(path_no_ext).name}.wav"


PREVIEW = [
    ("funk", "dusty", dict(kick="round", snare="fat", hat="trashy")),
    ("jungle", "sp", dict(kick="punch", snare="piccolo", hat="tight")),
    ("broken", "tape", dict(kick="dead", snare="dead", hat="dark")),
    ("halftime", "dusty", dict(kick="boomy", snare="ringy", hat="dark")),
    ("idm", "clean", dict(kick="machine", snare="machine", hat="thin")),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--count", type=int, default=5)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--preview", action="store_true", help="one of each style + a looped listening file")
    ap.add_argument("--format", choices=("wav", "flac"), default="wav")
    ap.add_argument("--four-bar-share", type=float, default=0.2, help="share of 4-bar loops (rest are 2 bars)")
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    if a.preview:
        jobs = PREVIEW
    else:
        styles = list(STYLES)
        jobs = [(styles[i % len(styles)], None, None) for i in range(a.count)]

    chain, index = [], []
    share = 0.0 if a.preview else a.four_bar_share
    for i, (style, char, models) in enumerate(jobs, 1):
        name, audio, meta = make_break(i, style, a.seed * 100003 + i, char, models, share)
        meta["file"] = write_audio(out / name, audio, a.format)
        (out / f"{name}.json").write_text(json.dumps(meta, indent=1))
        index.append({key: meta[key] for key in ("name", "file", "style", "bpm", "bars", "length_samples")})
        k = meta["kit"]
        print(f"{name}  ({meta['character']}; kick {k['kick']['model']}, snare {k['snare']['model']}, "
              f"hats {k['hat']['model']}; swing {meta['swing']:.2f}; {len(meta['onsets'])} hits)")
        if a.preview:
            chain += [np.tile(audio, (4, 1)), np.zeros((int(0.6 * SR), 2))]
    (out / "index.json").write_text(json.dumps({"version": 1, "sample_rate": SR, "loops": index}, indent=1))
    if a.preview:
        write_wav(out / "_listen_all_x4.wav", np.concatenate(chain))


if __name__ == "__main__":
    main()
