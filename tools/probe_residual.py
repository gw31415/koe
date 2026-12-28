"""Offline LPC ablation. Run with the original executable, like compare_dsp.py."""
import numpy as np
from scipy.linalg import solve_toeplitz
from scipy.signal import lfilter
from compare_dsp import SR, corpus, metrics, Path, sys, subprocess, TemporaryDirectory, wavfile


def main():
    # Give the estimator the entire stationary vowel. Avoid look-ahead claims.
    x = corpus()
    for order, radius in [(0, 1), (8, 1), (16, 1), (32, 1), (16, .92), (16, .75), (16, .5)]:
        taps, residual = [], []
        for z in x.astype(float):
            ac = np.array([z[k:] @ z[:len(z)-k] for k in range(order+1)])
            ac[0] *= 1.0001
            a = np.r_[1., -solve_toeplitz(ac[:-1], ac[1:])] if order else np.ones(1)
            a *= radius ** np.arange(len(a))
            taps.append(a)
            residual.append(lfilter(a, [1.], z))
        with TemporaryDirectory() as folder:
            src, dst = [Path(folder)/name for name in ('src.wav', 'out.wav')]
            wavfile.write(src, SR, np.array(residual, dtype='f').flatten())
            for pitch in (4, -4, 8):
                subprocess.run([sys.argv[1], src, dst, str(pitch), '0', '15'],
                               check=True, capture_output=True)
                y = np.r_[wavfile.read(dst)[1][88:], np.zeros(88)].reshape(x.shape)
                out = np.array([lfilter([1.], a, z) for a, z in zip(taps, y)])
                err, gross, _ = metrics(x, out, pitch, 0)
                print(order, radius, pitch, round(err, 3), gross, round(abs(out).max(), 3))


if __name__ == '__main__':
    main()
