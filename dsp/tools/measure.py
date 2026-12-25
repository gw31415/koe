"""合格条件 1-4, 6, 7 の実測(標準ライブラリだけ)。

python3 -I measure.py KOE_WAV OUTDIR in1.wav [in2.wav ...] [--only identity,pitch,formant,block,time]
"""
import array, cmath, math, os, struct, subprocess, sys

SR = 48000
DELAY = 144


def read(path):
    b = open(path, "rb").read()
    i = 12
    while i < len(b):
        tag, n = b[i:i + 4], struct.unpack("<I", b[i + 4:i + 8])[0]
        if tag == b"data":
            a = array.array("f", b[i + 8:i + 8 + n])
            return list(a)
        i += 8 + n + (n & 1)
    raise ValueError("no data")


def run(exe, src, dst, pitch, formant, block=32):
    p = subprocess.run([exe, src, dst, str(pitch), str(formant), str(block)],
                       capture_output=True, text=True, check=True)
    info = {}
    for tok in p.stderr.split():
        k, _, v = tok.partition("=")
        info[k] = float(v)
    return info


def lowpass(x, factor, taps=63):
    fc = 0.45 / factor
    m = taps // 2
    h = []
    for k in range(taps):
        t = k - m
        s = 2 * fc if t == 0 else math.sin(2 * math.pi * fc * t) / (math.pi * t)
        h.append(s * (0.54 - 0.46 * math.cos(2 * math.pi * k / (taps - 1))))
    pad = [0.0] * m + x + [0.0] * m
    return [math.sumprod(h, pad[i:i + taps]) for i in range(0, len(x), factor)]


def yin(x, start, win, lo, hi):
    """CMNDF の最初の谷。返り値は (周期, 谷の深さ)。"""
    base = x[start:start + win]
    e0 = math.sumprod(base, base)
    acc, d = 0.0, [1.0] * (hi + 1)
    e = e0
    for lag in range(1, hi + 1):
        e += x[start + win + lag - 1] ** 2 - x[start + lag - 1] ** 2
        diff = max(e0 + e - 2 * math.sumprod(base, x[start + lag:start + lag + win]), 0.0)
        acc += diff
        d[lag] = diff * lag / acc if acc > 0 else 1.0
    best = None
    for lag in range(lo, hi):
        if d[lag] < 0.12 and d[lag] <= d[lag + 1]:
            best = lag
            break
    if best is None:
        best = min(range(lo, hi), key=d.__getitem__)
    l, c, r = d[best - 1], d[best], d[best + 1]
    den = l - 2 * c + r
    frac = 0.5 * (l - r) / den if den > 0 else 0.0
    return best + max(-0.5, min(0.5, frac)), c


def f0_track(x, fmin, fmax, centers):
    y = lowpass(x, 4)
    lo, hi = max(2, int(12000 / fmax)), int(12000 / fmin) + 1
    win = 420
    out = []
    for c in centers:
        s = c // 4 - (win + hi) // 2
        if s < 0 or s + win + hi + 1 >= len(y):
            out.append(None)
            continue
        per, depth = yin(y, s, win, lo, hi)
        out.append((12000 / per, depth))
    return out


def voiced_centers(x, hop=480):
    rms_all = math.sqrt(math.sumprod(x, x) / len(x))
    cand = list(range(2400, len(x) - 2400, hop))
    tr = f0_track(x, 65, 600, cand)
    res = []
    for c, t in zip(cand, tr):
        seg = x[c - 720:c + 720]
        if t and t[1] < 0.15 and math.sqrt(math.sumprod(seg, seg) / len(seg)) > 0.5 * rms_all:
            res.append((c, t[0]))
    return res


def f0_ratio(x, y, p):
    vc = voiced_centers(x)
    tr = f0_track(y, 65 * min(p, 1) * 0.8, 600 * max(p, 1) * 1.2, [c + DELAY for c, _ in vc])
    ratios = sorted(t[0] / f for (_, f), t in zip(vc, tr) if t and t[1] < 0.4)
    if not ratios:
        return float("nan"), 0.0, 0
    med = ratios[len(ratios) // 2]
    good = sum(1 for r in ratios if abs(r / p - 1) < 0.03) / len(ratios)
    return med, good, len(ratios)


def fft(a):
    n = len(a)
    a = list(a)
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j |= bit
        if i < j:
            a[i], a[j] = a[j], a[i]
    m = 2
    while m <= n:
        tw = _twiddle(m)
        h = m // 2
        for s in range(0, n, m):
            lo = a[s:s + h]
            hi = [u * w for u, w in zip(a[s + h:s + m], tw)]
            a[s:s + h] = [u + v for u, v in zip(lo, hi)]
            a[s + h:s + m] = [u - v for u, v in zip(lo, hi)]
        m *= 2
    return a


_TW = {}


def _twiddle(m):
    if m not in _TW:
        _TW[m] = [cmath.exp(-2j * math.pi * k / m) for k in range(m // 2)]
    return _TW[m]


NFFT = 2048
ESR = 24000
GRID_HZ = ESR / NFFT
NBINS = NFFT // 2 + 1


def envelope(x24, centers, offset):
    """CheapTrick 風の包絡(F0 に合わせた窓と平滑化)を有声フレームで平均した dB。"""
    y48 = [v for v in x24]
    acc, count = [0.0] * NBINS, 0
    for c in centers:
        mid = (c + offset) // 2
        s = mid - 600
        if s < 0 or s + 1200 + 400 >= len(y48):
            continue
        per, depth = yin(y48, mid - 500, 600, 20, 400)
        if depth > 0.4:
            continue
        f0 = ESR / per
        half = int(1.5 * per)
        s = mid - half
        if s < 0 or mid + half >= len(y48):
            continue
        n = 2 * half + 1
        w = [0.5 + 0.5 * math.cos(math.pi * (i - half) / half) for i in range(n)]
        seg = y48[s:s + n]
        dc = math.sumprod(seg, w) / sum(w)
        frame = [(v - dc) * k for v, k in zip(seg, w)] + [0.0] * (NFFT - n)
        power = [abs(v) ** 2 for v in fft(frame)[:NBINS]]
        width = f0 * 2 / 3 / GRID_HZ
        ext = int(width) + 2
        mirrored = power[1:ext + 1][::-1] + power + power[-ext - 1:-1][::-1]
        cum = [0.0]
        for v in mirrored:
            cum.append(cum[-1] + v)

        def at(i):
            j = int(i)
            return cum[j] + (cum[j + 1] - cum[j]) * (i - j)
        sm = [(at(k + ext + 0.5 + width / 2) - at(k + ext + 0.5 - width / 2)) / width for k in range(NBINS)]
        lg = [math.log(v + 1e-12) for v in sm]
        cep = fft(lg + lg[-2:0:-1])
        lift = [0j] * NFFT
        for q in range(NFFT):
            tau = min(q, NFFT - q) / ESR
            arg = math.pi * f0 * tau
            sinc = math.sin(arg) / arg if arg else 1.0
            lift[q] = cep[q] * sinc * (1.3 - 0.3 * math.cos(2 * math.pi * f0 * tau))
        env = [v.real / NFFT * 10 / math.log(10) for v in fft(lift)[:NBINS]]
        mean = sum(env[17:427]) / 410
        acc = [t + e - mean for t, e in zip(acc, env)]
        count += 1
    return [v / max(count, 1) for v in acc]


def warp(ein, eout, f0in=0.0, f0out=0.0):
    """eout(f) ≈ ein(f/α) + c となる α と残差 dB。

    包絡は倍音でしか標本化されないので、その信号の F0 より下は比べない。
    """
    def at(e, hz):
        i = hz / GRID_HZ
        j = int(i)
        if j >= NBINS - 1:
            return e[-1]
        return e[j] + (e[j + 1] - e[j]) * (i - j)
    best = (1e18, 1.0)
    freqs = [200.0 * (4500 / 200) ** (k / 299) for k in range(300)]
    ref = [at(ein, f) for f in freqs]
    for k in range(-500, 501):
        alpha = math.exp(k * 0.0015)
        d = [at(eout, f * alpha) - r for f, r in zip(freqs, ref) if f >= f0in and f * alpha >= f0out]
        m = sum(d) / len(d)
        err = sum((v - m) ** 2 for v in d) / len(d)
        if err < best[0]:
            best = (err, alpha)
    return best[1], math.sqrt(best[0])


def rms(x):
    return math.sqrt(math.sumprod(x, x) / len(x))


def max_slope(x):
    return max(abs(b - a) for a, b in zip(x, x[1:]))


def main():
    argv = sys.argv[1:]
    only = {"identity", "pitch", "formant", "block", "time"}
    if "--only" in argv:
        i = argv.index("--only")
        only = set(argv[i + 1].split(","))
        del argv[i:i + 2]
    exe, outdir, srcs = argv[0], argv[1], argv[2:]
    os.makedirs(outdir, exist_ok=True)
    for src in srcs:
        name = os.path.basename(src)[:-4]
        x = read(src)
        print(f"== {name}", flush=True)
        dst = f"{outdir}/{name}_0_0.wav"
        info = run(exe, src, dst, 0, 0)
        y = read(dst)
        ref = [0.0] * DELAY + x[:-DELAY]
        err = [a - b for a, b in zip(y, ref)]
        if "identity" in only:
            e = math.sumprod(err, err)
            snr = 10 * math.log10(math.sumprod(ref, ref) / e) if e > 0 else float("inf")
            lag = max(range(0, 400), key=lambda k: math.sumprod(x[10000:30000], y[10000 + k:30000 + k]))
            print(f"identity snr={snr:.1f}dB reported_latency={int(info['latency_samples'])} measured_lag={lag}")
        vc = [c for c, _ in voiced_centers(x)]
        ein = None
        cases = []
        if "pitch" in only:
            cases += [(s, 0) for s in (-12, -7, -3, 3, 7, 12)]
        if "formant" in only:
            cases += [(0, s) for s in (-7, -3, 3, 7)]
        for p, f in cases:
            dst = f"{outdir}/{name}_{p}_{f}.wav"
            run(exe, src, dst, p, f)
            y = read(dst)
            pr, fr = 2 ** (p / 12), 2 ** (f / 12)
            med, good, n = f0_ratio(x, y, pr)
            if ein is None:
                ein = envelope(lowpass(x, 2), vc, 0)
            eout = envelope(lowpass(y, 2), vc, DELAY)
            f0in = sorted(f0 for _, f0 in voiced_centers(x))
            f0in = f0in[len(f0in) // 2]
            raw, _ = warp(ein, eout)
            alpha, resid = warp(ein, eout, f0in, f0in * pr)
            gain = 20 * math.log10(rms(y) / rms(x))
            print(f"p={p:+3} f={f:+3}  f0_err={100 * (med / pr - 1):+6.2f}% (within3%:{100 * good:3.0f}% n={n})"
                  f"  env_err={100 * (alpha / fr - 1):+6.2f}% (all_band={100 * (raw / fr - 1):+6.2f}%) resid={resid:.1f}dB  level={gain:+.1f}dB"
                  f"  slope={max_slope(y) / max_slope(x):.2f}", flush=True)
        if "block" in only:
            for p, f in ((0, 0), (5, -4), (-7, 6)):
                outs = []
                for block in (16, 32, 128, 512):
                    dst = f"{outdir}/{name}_b{block}.wav"
                    run(exe, src, dst, p, f, block)
                    outs.append(open(dst, "rb").read())
                print(f"block 16/32/128/512 p={p} f={f} identical={all(o == outs[0] for o in outs)}")
        if "time" in only:
            for p, f in ((0, 0), (12, 12), (-12, -12), (12, -12), (7, 7)):
                runs = [run(exe, src, f"{outdir}/{name}_t.wav", p, f, 32) for _ in range(3)]
                print(f"time p={p:+} f={f:+} pull_max_us(min of 3)={min(r['pull_max_us'] for r in runs):.1f}"
                      f" pull_mean_us={min(r['pull_mean_us'] for r in runs):.2f}"
                      f" push_max_us={min(r['push_max_us'] for r in runs):.1f}"
                      f" push_mean_us={min(r['push_mean_us'] for r in runs):.2f}")


if __name__ == "__main__":
    main()
