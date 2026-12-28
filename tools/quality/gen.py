"""Makes the test signal in WAV, FLAC and MP3, the truth it was made from, and (optionally) fixtures.

    /tmp/refvenv/bin/python tools/quality/gen.py OUTDIR SECONDS

The signal is a log sweep 40 Hz to 18 kHz at -6 dBFS in the left channel, a sweep the other way in the
right, and low-level white noise over both. It is deterministic (seed 1), so the numbers can be repeated.
The truth is kept as int16 in OUTDIR/truth.npy, so a lossless decode can be checked bit for bit.
"""

import sys
import wave
from pathlib import Path

import av
import numpy as np

RATE = 44100


def signal(seconds: float) -> np.ndarray:
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    f0, f1 = 40.0, 18000.0
    k = np.log(f1 / f0) / max(seconds, 1e-9)
    phase = 2 * np.pi * f0 * (np.exp(k * t) - 1) / k
    left = 0.5 * np.sin(phase)
    right = 0.5 * np.sin(2 * np.pi * f0 * (np.exp(k * (seconds - t)) - 1) / k)
    rng = np.random.default_rng(1)
    noise = rng.standard_normal((n, 2)) * 0.003
    x = np.stack([left, right], axis=1) + noise
    return np.clip(np.round(x * 32767), -32768, 32767).astype(np.int16)


def write_wav(path: Path, pcm: np.ndarray) -> None:
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())


def encode(path: Path, codec: str, pcm: np.ndarray, **opts) -> None:
    out = av.open(str(path), "w")
    stream = out.add_stream(codec, rate=RATE, layout="stereo")
    for k, v in opts.items():
        setattr(stream.codec_context, k, v)
    resampler = av.AudioResampler(format=stream.codec_context.format, layout="stereo", rate=RATE)
    frame = av.AudioFrame.from_ndarray(np.ascontiguousarray(pcm.reshape(1, -1)), format="s16", layout="stereo")
    frame.sample_rate = RATE
    for f in resampler.resample(frame) + resampler.resample(None):
        for p in stream.encode(f):
            out.mux(p)
    for p in stream.encode():
        out.mux(p)
    out.close()


def main() -> None:
    outdir = Path(sys.argv[1])
    seconds = float(sys.argv[2])
    outdir.mkdir(parents=True, exist_ok=True)
    pcm = signal(seconds)
    np.save(outdir / "truth.npy", pcm)
    write_wav(outdir / "tone.wav", pcm)
    encode(outdir / "tone.flac", "flac", pcm)
    encode(outdir / "tone.mp3", "libmp3lame", pcm, bit_rate=192000)
    for p in sorted(outdir.iterdir()):
        print(p, p.stat().st_size)


if __name__ == "__main__":
    main()
