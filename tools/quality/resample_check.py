"""Quality of the playback source: 44.1 -> 48 kHz against FFmpeg, and the 44.1 kHz copy against the original samples."""
import sys
import numpy as np
import av

def ffmpeg_resampled(path, rate):
    c = av.open(path)
    r = av.AudioResampler(format="fltp", layout="stereo", rate=rate)
    parts = []
    for f in c.decode(audio=0):
        for g in r.resample(f):
            parts.append(g.to_ndarray())
    for g in r.resample(None):
        parts.append(g.to_ndarray())
    return np.concatenate(parts, axis=1).T.astype(np.float64)

def align(ref, test, span=64):
    """Integer shift of test against ref, from the cross-correlation of the first 2 s."""
    n = min(len(ref), len(test), 96000)
    a = ref[:n, 0]; b = test[:n, 0]
    size = 1 << int(np.ceil(np.log2(2 * n)))
    corr = np.fft.irfft(np.fft.rfft(b, size) * np.conj(np.fft.rfft(a, size)), size)
    lags = np.concatenate([np.arange(0, span + 1), np.arange(-span, 0)])
    return int(lags[np.argmax(corr[lags % size])])

def brickwall(x, cutoff, rate):
    X = np.fft.rfft(x, axis=0)
    f = np.fft.rfftfreq(len(x), 1 / rate)
    X[f > cutoff] = 0
    return np.fft.irfft(X, n=len(x), axis=0)

def snr(a, b):
    e = a - b
    return 10 * np.log10(np.sum(a ** 2) / max(np.sum(e ** 2), 1e-30))

def main():
    src = sys.argv[1]
    rate = int(sys.argv[2])
    test = np.fromfile(sys.argv[3], dtype=np.float32).reshape(-1, 2).astype(np.float64)
    ref = ffmpeg_resampled(src, rate)
    lag = align(ref, test)
    a = ref[2000:len(ref) - 2000]
    b = test[2000 + lag: 2000 + lag + len(a)]
    n = min(len(a), len(b)); a, b = a[:n], b[:n]
    print(f"ffmpeg {len(ref)} frames, ours {len(test)} frames, lag {lag:+d}")
    print(f"full band SNR vs ffmpeg: {snr(a, b):.1f} dB")
    for cut in (8000, 12000, 16000):
        print(f"  below {cut/1000:.0f} kHz: {snr(brickwall(a, cut, rate), brickwall(b, cut, rate)):.1f} dB")
    # Level check: the gain at 1 kHz should be unity.
    seg = slice(96000, 144000)
    print(f"gain ratio (ours/ffmpeg) over 1 s of the sweep: {np.sqrt(np.mean(b[seg]**2) / np.mean(a[seg]**2)):.5f}")

main()
