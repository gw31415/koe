"""Moving F0 and vowel transitions. Compare old/new with a harmonic energy search."""
import numpy as np
from compare_dsp import SR, VOWELS, envelope, Path, sys, subprocess, TemporaryDirectory, wavfile


def main():
    t = np.arange(3*SR)/SR
    f0 = 200-100*np.cos(2*np.pi*t/1.5)+7*np.sin(2*np.pi*t*5)
    phase = 2*np.pi*np.cumsum(f0)/SR
    x = np.zeros_like(t)
    weights = np.maximum(0, 1-abs(t[:, None]-.5-np.arange(3)))
    weights /= weights.sum(axis=1)[:, None]
    for k in range(1, 46):
        amp = sum(weights[:, j]*envelope(k*f0, c) for j, c in enumerate(VOWELS))
        x += amp*np.sin(k*phase)/k**.65
    x *= .25/abs(x).max()
    with TemporaryDirectory() as folder:
        src, dst = [Path(folder)/name for name in ('src.wav', 'out.wav')]
        wavfile.write(src, SR, x.astype('f'))
        print('engine pitch formant median_abs_cents p95_abs_cents above_50_cents frames')
        for p, f in [(0, 2), (.1, 2), (4, 2), (-4, -2), (8, 4)]:
            for exe in sys.argv[1:]:
                subprocess.run([exe, src, dst, str(p), str(f), '15'],
                               capture_output=True, check=True)
                y = wavfile.read(dst)[1][88:]
                error = []
                freq = np.arange(60, 601)
                for i in range(2400, len(y)-960, 480):
                    m = abs(np.fft.rfft(y[i-960:i+960]*np.hanning(1920), SR))
                    # Square-root compression lowers the weight of strong resonances.
                    energy = np.sqrt(m[freq[:, None]*np.arange(1, 11)]).sum(axis=1)
                    measured = freq[energy.argmax()]
                    error.append(abs(1200*np.log2(measured/f0[i])-100*p))
                print(Path(exe).name, p, f, round(np.median(error), 2),
                      round(np.percentile(error, 95), 2), sum(e > 50 for e in error), len(error))


if __name__ == '__main__':
    main()
