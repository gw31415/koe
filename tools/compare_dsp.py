"""uv run --with numpy --with scipy python tools/compare_dsp.py OLD NEW ..."""
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt

SR = 48000
N = 12000
VOWELS = [(710, 1150, 2600), (300, 2200, 3000), (420, 1350, 2300)]
PITCHES = [100, 155, 225, 330, 440]
SETTINGS = [(0, 0), (0, 2), (0.1, 2), (4, 0), (4, 2), (6, 3),
            (8, 4), (-4, -2), (5, -2), (-5, 2), (12, 12), (-12, -12)]


def envelope(hz, centers):
    return 0.025 + sum(a / (1 + ((hz - c) / width)**2)
                       for c, width, a in zip(centers, (85, 115, 175), (1, .7, .45)))


def corpus():
    rng = np.random.default_rng(671)
    t = np.arange(N) / SR
    frames = []
    for centers in VOWELS:
        for f0 in PITCHES:
            f = np.arange(f0, 10000, f0)
            x = (envelope(f, centers) / f**.65) @ np.sin(2*np.pi*f[:, None]*t)
            frames.append(x * (.2 / abs(x).max()))
    for lo, hi in [(3000, 10000), (5000, 14000), (600, 9000)]:
        x = sosfilt(butter(4, (lo, hi), fs=SR, btype='band', output='sos'),
                    rng.normal(size=N))
        frames.append(.04*x)
    return np.asarray(frames, dtype='f')


def metrics(x, y, pitch, formant):
    # Compare resolved harmonics with the analytically shifted target, ignoring overall gain.
    errors, cents = [], []
    for j, centers in enumerate(VOWELS):
        for k, f0 in enumerate(PITCHES):
            z = y[j*len(PITCHES)+k, 3600:11600]
            spectrum = abs(np.fft.rfft(z*np.hanning(len(z)), SR))
            target = f0 * 2**(pitch/12)
            hz = np.arange(target, 4000, target)
            hz = hz[(hz >= 500) & (hz < 9500 * 2**(formant/12))]
            measured = spectrum[np.rint(hz).astype(int)]
            ideal = envelope(hz / 2**(formant/12), centers) / hz**.65
            errors.append(np.std(20*np.log10((measured+1e-9)/ideal)))
            # Search pitch via normalised autocorrelation, independently of requested F0.
            ac = np.fft.irfft(abs(np.fft.rfft(z, 16384))**2)
            energy = np.r_[0., np.cumsum(z.astype(float)**2)]
            lag = np.arange(40, 1700)
            score = 2*ac[lag]/(energy[-1]-energy[lag]+energy[-1-lag]+1e-15)
            peaks = np.where((score[1:-1] > score[:-2]) & (score[1:-1] >= score[2:]))[0]+1
            if len(peaks):
                # Fractional lags prevent an integer multiple winning on rounding alone.
                left, mid, right = score[peaks-1], score[peaks], score[peaks+1]
                frac = .5*(left-right)/(left-2*mid+right)
                vertex = mid + .25*(right-left)*frac
                i = np.argmax(vertex-.00004*lag[peaks])
                period = lag[peaks[i]]+frac[i]
                cents.append(abs(1200*np.log2(SR/period/target)))
            else:
                cents.append(1200)
    noise = x[-3:, 2400:-200]
    diff = y[-3:, 2400:-200]-noise
    return np.mean(errors), sum(v > 50 for v in cents), 20*np.log10(
        np.linalg.norm(noise)/(np.linalg.norm(diff)+1e-12))


def main():
    x = corpus()
    with TemporaryDirectory() as folder:
        src, dst = [Path(folder)/name for name in ('src.wav', 'out.wav')]
        wavfile.write(src, SR, x.flatten())
        print('pitch formant engine envelope_sd_dB gross_F0_of_15 noise_SNR_dB')
        for p, f in SETTINGS:
            for exe in sys.argv[1:]:
                r = subprocess.run([exe, src, dst, str(p), str(f), '15'],
                                   check=True, capture_output=True)
                assert b'latency_samples=88 ' in r.stderr
                rate, y = wavfile.read(dst)
                assert rate == SR and np.isfinite(y).all()
                y = np.r_[y[88:], np.zeros(88)].reshape(x.shape)
                e, g, n = metrics(x, y, p, f)
                print(p, f, Path(exe).name, round(e, 3), g, round(n, 2), flush=True)


if __name__ == '__main__':
    main()
