"""Measure hard-tune traits of vocal stems. Private reference analysis only.

usage: python -I tools/analyze_refs.py OUT_JSON PLOT_DIR FILE...
"""
import json
import sys
from pathlib import Path

import librosa
import matplotlib
import numpy as np
import torch
import torchcrepe

matplotlib.use("Agg")
import matplotlib.pyplot as plt

SR = 16000
HOP = 80  # 5 ms
FHOP = 32  # 2 ms, short-window track used only for transition timing
INK, BLUE, GRID = "#1a1a19", "#2a78d6", "#e4e3df"


def crepe_track(x):
    f0, per = torchcrepe.predict(
        torch.from_numpy(x)[None].float(), SR, HOP, 60, 1000, "full",
        decoder=torchcrepe.decode.weighted_argmax, return_periodicity=True,
        batch_size=1024, device="cuda" if torch.cuda.is_available() else "cpu")
    per = torchcrepe.filter.median(per, 3)
    f0, per = f0[0].cpu().numpy(), per[0].cpu().numpy()
    rms = librosa.feature.rms(y=x, frame_length=1024, hop_length=HOP)[0][: len(f0)]
    loud = 20 * np.log10(rms + 1e-9) > 20 * np.log10(np.percentile(rms, 99) + 1e-9) - 35
    voiced = (per > 0.7) & loud
    return 69 + 12 * np.log2(f0 / 440), voiced, per


def tuning(midi, voiced):
    """Offset from A440 in cents and concentration R (1 = every frame on one grid)."""
    z = np.exp(2j * np.pi * midi[voiced]).mean()
    return float(np.angle(z) / (2 * np.pi) * 100), float(abs(z))


def note_runs(midi, voiced, off):
    """(start, end, note) runs of constant nearest note over voiced frames."""
    note = np.where(voiced, np.round(midi - off / 100), np.nan)
    runs, s = [], 0
    for i in range(1, len(note) + 1):
        if i == len(note) or note[i] != note[s]:
            if not np.isnan(note[s]):
                runs.append((s, i, int(note[s])))
            s = i
    return runs


def transition_times(x, runs, off):
    """10-90 % time (ms) between consecutive held notes joined by voiced audio."""
    f = librosa.yin(x, fmin=70, fmax=900, sr=SR, frame_length=640, hop_length=FHOP)
    m = 69 + 12 * np.log2(f / 440) - off / 100
    k = HOP / FHOP
    held = [r for r in runs if r[1] - r[0] >= 16]
    out = []
    for (_, ae, an), (bs, _, bn) in zip(held, held[1:]):
        if not (0 <= bs - ae <= 20 and 1 <= abs(bn - an) <= 5):
            continue
        seg = m[int((ae - 8) * k): int((bs + 8) * k)]
        p = (seg - an) / (bn - an)
        hi = np.flatnonzero(p >= 0.9)
        if not len(hi):
            continue
        lo = np.flatnonzero(p[: hi[0]] <= 0.1)
        if len(lo):
            out.append((hi[0] - lo[-1]) * FHOP / SR * 1000)
    return out


def harmony(y, sr, midi, voiced, held_mask):
    """Level of a second voice at each interval vs the lead, on held frames."""
    n = 8192
    S = np.abs(librosa.stft(y, n_fft=n, hop_length=HOP * sr // SR))
    frames = [i for i in np.flatnonzero(held_mask) if i < S.shape[1]][::4]
    ivs = {"-12": -12, "-4": -4, "-3": -3, "+3": 3, "+4": 4, "+7": 7,
           "ctl-1.5": -1.5, "ctl+1.5": 1.5, "ctl+5.6": 5.6}
    got = {k: [] for k in ivs}
    for i in frames:
        f0 = 440 * 2 ** ((midi[i] - 69) / 12)
        lead_h = f0 * np.arange(1, 25)
        lead = np.mean([S[int(round(h * n / sr)), i] for h in lead_h[:8]]) + 1e-9
        for name, st in ivs.items():
            h = f0 * 2 ** (st / 12) * np.arange(1, 13)
            clear = [v for v in h if v < sr / 2 and np.min(np.abs(lead_h - v)) > max(0.03 * v, 2 * sr / n)]
            clear = clear[:6]
            if clear:
                got[name].append(np.mean([S[int(round(v * n / sr)), i] for v in clear]) / lead)
    floor = np.median(np.concatenate([got[k] for k in ivs if k.startswith("ctl")]))
    res = {}
    for k, v in got.items():
        if not k.startswith("ctl") and v:
            db = 20 * np.log10(np.array(v) + 1e-9)
            res[k] = {"median_db": round(float(np.median(db)), 1),
                      "frac_present": round(float(np.mean(db > 20 * np.log10(floor) + 12)), 3)}
    return res


def gcc_delay(mid, side, sr):
    """Sharpest mid/side lag in 5-40 ms (phase transform). Low prominence = no fixed delay."""
    n = 1 << 15
    acc = np.zeros(n)
    for s in range(0, len(mid) - n // 2, n // 2):
        a, b = mid[s:s + n // 2], side[s:s + n // 2]
        if np.sqrt(np.mean(b ** 2)) < 1e-4:
            continue
        c = np.fft.rfft(b, n) * np.conj(np.fft.rfft(a, n))
        acc += np.abs(np.fft.irfft(c / (np.abs(c) + 1e-9), n))
    lo, hi = int(0.005 * sr), int(0.040 * sr)
    w = acc[lo:hi]
    if not w.any():
        return None
    p = int(np.argmax(w))
    return {"lag_ms": round((p + lo) / sr * 1000, 1), "prominence": round(float(w[p] / np.median(w)), 1)}


def plot(path, name, midi, voiced, off, dev):
    fig, (a, b) = plt.subplots(1, 2, figsize=(12, 3.6), width_ratios=[2.4, 1])
    win = int(8 * SR / HOP)
    cum = np.concatenate([[0], np.cumsum(voiced)])
    s = int(np.argmax(cum[win:] - cum[:-win])) if len(voiced) > win else 0
    m = np.where(voiced, midi - off / 100, np.nan)[s:s + win]
    t = (np.arange(len(m)) + s) * HOP / SR
    a.plot(t, m, ".", ms=2.5, color=BLUE)
    if np.isfinite(m).any():
        a.set_yticks(np.arange(np.floor(np.nanpercentile(m, 1)), np.ceil(np.nanpercentile(m, 99)) + 1))
        a.set_yticklabels([librosa.midi_to_note(int(v)) for v in a.get_yticks()], fontsize=7)
    a.set(title=f"{name}: pitch, busiest 8 s", xlabel="seconds")
    b.hist(dev, bins=np.arange(-50, 51, 4), color=BLUE, edgecolor="white", linewidth=1)
    b.set(title="cents from nearest note (held)", xlabel="cents", ylabel="frames")
    for ax in (a, b):
        ax.grid(color=GRID, lw=0.6)
        ax.set_axisbelow(True)
        ax.tick_params(colors=INK)
        ax.spines[["top", "right"]].set_visible(False)
    fig.tight_layout()
    fig.savefig(path, dpi=110)
    plt.close(fig)


def analyze(path, plots):
    y, sr = librosa.load(path, sr=None, mono=False)
    y = np.atleast_2d(y)
    mid = y.mean(axis=0)
    x = librosa.resample(mid, orig_sr=sr, target_sr=SR)
    midi, voiced, _ = crepe_track(x)
    off, _ = tuning(midi, voiced)
    runs = note_runs(midi, voiced, off)
    held_mask = np.zeros(len(midi), bool)
    devs, vib = [], []
    for s, e, n in runs:
        if e - s >= 20:  # 100 ms; edges are transitions
            held_mask[s + 3:e - 3] = True
            d = 100 * (midi[s + 3:e - 3] - off / 100 - n)
            devs.extend(d)
            if e - s >= 50:
                vib.append(2 * np.sqrt(2) * np.std(d))
    devs = np.array(devs)
    off2, r = tuning(midi, held_mask)
    short = [q for q in runs if q[1] - q[0] >= 3]
    flips = sum(1 for p, q, s in zip(short, short[1:], short[2:])
                if p[2] == s[2] and 1 <= abs(q[2] - p[2]) <= 2 and q[1] - q[0] < 20
                and q[0] - p[1] <= 2 and s[0] - q[1] <= 2)
    vsec = voiced.sum() * HOP / SR
    tt = transition_times(x, runs, off)
    hz = 440 * 2 ** ((midi[voiced] - 69) / 12)
    pct = lambda a, q: round(float(np.percentile(a, q)), 1) if len(a) else None
    res = {
        "voiced_seconds": round(float(vsec), 1),
        "f0_hz_p5_p50_p95": [pct(hz, 5), pct(hz, 50), pct(hz, 95)],
        "tuning_offset_cents": round(off, 1),
        "grid_concentration_R": round(r, 3),
        "held_abs_cents_median": pct(np.abs(devs), 50),
        "held_within_5_10_20_cents_pct": [round(float(np.mean(np.abs(devs) <= c) * 100), 1) for c in (5, 10, 20)],
        "vibrato_p2p_cents_median": pct(vib, 50),
        "transition_ms_p25_p50_p75": [pct(tt, 25), pct(tt, 50), pct(tt, 75)],
        "transitions_counted": len(tt),
        "neighbor_flips_per_voiced_s": round(float(flips / max(vsec, 1e-9)), 2),
    }
    if len(y) == 2:
        side = (y[0] - y[1]) / 2
        hop = HOP * sr // SR
        em = librosa.feature.rms(y=mid, frame_length=2048, hop_length=hop)[0][: len(voiced)]
        es = librosa.feature.rms(y=side, frame_length=2048, hop_length=hop)[0][: len(voiced)]
        v = voiced[: len(em)]
        res["side_to_mid_db"] = round(float(10 * np.log10((es[v] ** 2).sum() / (em[v] ** 2).sum() + 1e-12)), 1)
        res["lr_correlation"] = round(float(np.corrcoef(y[0], y[1])[0, 1]), 3)
        smidi, sv, _ = crepe_track(librosa.resample(side, orig_sr=sr, target_sr=SR))
        both = voiced & sv[: len(voiced)] & np.r_[es > 0.1 * em, np.zeros(len(voiced) - len(em), bool)]
        diff = 100 * (smidi[: len(voiced)][both] - midi[both])
        near = np.abs(diff[np.abs(diff) < 60])
        res["side_pitched_frac"] = round(float(both.sum() / max(voiced.sum(), 1)), 3)
        res["side_vs_mid_abs_cents_median"] = pct(near, 50)
        res["mid_side_delay"] = gcc_delay(mid, side, sr)
    res["harmony"] = harmony(mid, sr, midi, held_mask, held_mask)
    name = Path(path).stem
    plot(plots / f"{name[:40]}.png", name[:40], midi, voiced, off, devs)
    return res


def step_floor():
    """Transition time the estimator reports for a truly instant note change."""
    f = np.where(np.arange(SR * 4) // (SR // 4) % 2, 246.94, 220.0)
    ph = 2 * np.pi * np.cumsum(f) / SR
    x = (sum(np.sin(k * ph) / k for k in range(1, 8)) * 0.2).astype(np.float32)
    midi, voiced, _ = crepe_track(x)
    off, r = tuning(midi, voiced)
    runs = note_runs(midi, voiced, off)
    tt = transition_times(x, runs, off)
    dev = [100 * (midi[s + 3:e - 3] - off / 100 - n) for s, e, n in runs if e - s >= 20]
    return float(np.median(tt)), r, float(np.median(np.abs(np.concatenate(dev))))


if __name__ == "__main__":
    out, plots, files = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3:]
    plots.mkdir(parents=True, exist_ok=True)
    floor, r, cents = step_floor()
    assert floor < 40 and r > 0.9 and cents < 10, (floor, r, cents)  # self-check on a perfect synthetic step
    results = {"_instant_step_floor_ms": round(floor, 1), "_synthetic_R": round(r, 3), "_synthetic_held_cents": round(cents, 1)}
    for f in files:
        results[Path(f).stem] = analyze(f, plots)
        print(Path(f).stem, json.dumps(results[Path(f).stem]), flush=True)
    out.write_text(json.dumps(results, indent=1))
