"""Compares miniaudio's decoder with FFmpeg's (through PyAV) on the same files, and both with the truth.

    /tmp/refvenv/bin/python tools/quality/compare.py DIR /tmp/bl-dump

For WAV and FLAC the truth is exact, so a correct decoder matches it bit for bit. For MP3 the truth is
not reachable (the encoder lost it), so the two decoders are compared: MP3 decoders can differ by an
encoder-delay offset, which is searched for first, then the error is measured after alignment.
"""

import subprocess
import sys
import tempfile
from fractions import Fraction
from pathlib import Path

import av
import numpy as np


def ffmpeg_float(path: Path) -> np.ndarray:
    """FFmpeg's decode of the whole file, as interleaved float32 stereo."""
    c = av.open(str(path))
    stream = c.streams.audio[0]
    rate = stream.rate
    resampler = av.AudioResampler(format="fltp", layout="stereo", rate=rate)
    parts = []
    for f in c.decode(audio=0):
        for g in resampler.resample(f):
            parts.append(g.to_ndarray())
    for g in resampler.resample(None):
        parts.append(g.to_ndarray())
    c.close()
    planar = np.concatenate(parts, axis=1)
    return planar.T.astype(np.float32), rate


def miniaudio_float(dump: str, path: Path) -> np.ndarray:
    with tempfile.NamedTemporaryFile(suffix=".f32") as tmp:
        info = subprocess.run([dump, str(path), tmp.name], check=True, capture_output=True, text=True).stdout.split()
        rate, channels, frames = int(info[0]), int(info[1]), int(info[2])
        data = np.fromfile(tmp.name, dtype=np.float32)
    return data.reshape(-1, channels), rate


def snr_db(ref: np.ndarray, test: np.ndarray) -> float:
    err = np.sum((ref - test) ** 2)
    sig = np.sum(ref ** 2)
    if err == 0:
        return float("inf")
    return 10 * np.log10(sig / err)


def best_lag(ref: np.ndarray, test: np.ndarray, span: int) -> int:
    """The shift of `test` against `ref` (in frames) that lines them up best, searched within +-span."""
    n = min(len(ref), len(test), 44100 * 30)
    a = ref[:n, 0].astype(np.float64)
    b = test[:n, 0].astype(np.float64)
    size = 1 << int(np.ceil(np.log2(2 * n)))
    corr = np.fft.irfft(np.fft.rfft(b, size) * np.conj(np.fft.rfft(a, size)), size)
    lags = np.concatenate([np.arange(0, span + 1), np.arange(-span, 0)])
    values = corr[lags % size]
    return int(lags[np.argmax(values)])


def report(name: str, ref: np.ndarray, test: np.ndarray, lag: int) -> None:
    if lag > 0:
        ref, test = ref[lag:], test[: len(test) - lag]
    elif lag < 0:
        ref, test = ref[: len(ref) + lag], test[-lag:]
    n = min(len(ref), len(test))
    ref, test = ref[:n], test[:n]
    diff = np.abs(ref.astype(np.float64) - test.astype(np.float64))
    exact = np.array_equal(ref, test)
    print(
        f"  {name:34s} frames={n}  lag={lag:+d}  max_err={diff.max():.3e}  "
        f"mean_err={diff.mean():.3e}  SNR={snr_db(ref, test):7.1f} dB  bit_exact={exact}"
    )


def main() -> None:
    folder = Path(sys.argv[1])
    dump = sys.argv[2]
    truth = np.load(folder / "truth.npy").astype(np.float32) / 32768.0
    for name in ["tone.wav", "tone.flac", "tone.mp3"]:
        path = folder / name
        mini, rate_m = miniaudio_float(dump, path)
        ref, rate_f = ffmpeg_float(path)
        print(f"{name}: rate {rate_m} Hz, miniaudio {len(mini)} frames, ffmpeg {len(ref)} frames")
        if name != "tone.mp3":
            report("miniaudio vs truth", truth, mini, 0)
            report("ffmpeg vs truth", truth, ref, 0)
            report("miniaudio vs ffmpeg", ref, mini, 0)
        else:
            lag = best_lag(ref, mini, 4096)
            report("miniaudio vs ffmpeg (aligned)", ref, mini, lag)
            report("miniaudio vs ffmpeg (no shift)", ref, mini, 0)


if __name__ == "__main__":
    main()
