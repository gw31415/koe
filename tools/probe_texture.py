"""Transient, aspiration and block-boundary checks for compare_dsp.py binaries."""
from compare_dsp import SR, N, corpus, Path, sys, subprocess, TemporaryDirectory, wavfile
import numpy as np
from scipy.signal import butter, sosfilt


def main():
    rng = np.random.default_rng(867)
    voice = corpus()[1]
    t = np.arange(N)/SR
    hiss = butter(4, [4000, 9500], fs=SR, btype='band', output='sos')
    noise = sosfilt(hiss, rng.normal(size=N))
    stops = np.zeros_like(voice)
    for start in range(800, N-800, 1200):
        stops[start:start+200] = noise[start:start+200]*.15*np.exp(-np.arange(200)/80)
    breath = voice + noise*.012*(1+.6*np.cos(2*np.pi*155*t))
    x = np.r_[stops, np.zeros(1200), breath, voice]
    with TemporaryDirectory() as folder:
        src, dst = [Path(folder)/name for name in ('src.wav', 'out.wav')]
        wavfile.write(src, SR, x.astype('f'))
        print('engine pitch formant burst_SNR_dB peak_offset_samples breath_4_9k_delta_dB')
        for p, f in [(4, 2), (-4, -2), (0, 2), (8, 4)]:
            for exe in sys.argv[1:]:
                outputs = []
                for block in (15, 512):
                    subprocess.run([exe, src, dst, str(p), str(f), str(block)],
                                   capture_output=True, check=True)
                    outputs.append(wavfile.read(dst)[1][88:])
                assert np.array_equal(*outputs)
                y = outputs[0]
                snr = 20*np.log10(np.linalg.norm(stops)/np.linalg.norm(stops-y[:N]))
                peak = np.argmax(abs(y[:N]))-np.argmax(abs(stops))
                def level(z):
                    return np.linalg.norm(sosfilt(hiss, z)[N+3600:2*N])
                print(Path(exe).name, p, f, round(snr, 2), peak,
                      round(20*np.log10(level(y)/level(x)), 2))


if __name__ == '__main__':
    main()
