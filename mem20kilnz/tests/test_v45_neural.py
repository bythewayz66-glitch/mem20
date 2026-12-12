"""v4.5 slice 6 — real CPU neural inference behind Family L.

Jesse, Dec 11 2026: "Build real CPU inference behind Family L".
Model: SimianLuo/LCM_Dreamshaper_v7 (MIT), ONNX Runtime CPU.
Weights (4.1 GB) live in the neural cache, never in git; fetch
with tools/fetch_neural.py. The generation tests therefore skip
with the reason named when the backend or weights are absent —
and run real diffusion inference when they are present. Test
generation is bounded to 128x128, 2 LCM steps so the suite
cannot hang on fp32 CPU inference; the op itself defaults to
256x256, 4 steps, guidance 8.0 (the model author's settings).
"""

from __future__ import annotations

import hashlib
import math
import struct
import zlib

import pytest

from mem20kilnz.errors import OpFailed
from mem20kilnz.rpc import Kiln


def _status(kiln, verify=False):
    return kiln.op({"op": "gen_neural_status", "verify": verify})["data"]


def _png_pixels(path):
    """Decode an 8-bit RGBA PNG written by stb_image_write."""
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    idat = b""
    width = height = None
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        if ctype == b"IHDR":
            width, height = struct.unpack(">II", chunk[:8])
            assert chunk[8] == 8 and chunk[9] == 6  # 8-bit RGBA
        elif ctype == b"IDAT":
            idat += chunk
        pos += 12 + length
    raw = zlib.decompress(idat)
    stride = width * 4 + 1
    pixels = []
    prev = bytearray(width * 4)
    for y in range(height):
        row = bytearray(raw[y * stride + 1:(y + 1) * stride])
        filt = raw[y * stride]
        for i in range(len(row)):
            left = row[i - 4] if i >= 4 else 0
            up = prev[i]
            up_left = prev[i - 4] if i >= 4 else 0
            if filt == 1:
                row[i] = (row[i] + left) & 0xFF
            elif filt == 2:
                row[i] = (row[i] + up) & 0xFF
            elif filt == 3:
                row[i] = (row[i] + (left + up) // 2) & 0xFF
            elif filt == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                pred = left if (pa <= pb and pa <= pc) else (up if pb <= pc else up_left)
                row[i] = (row[i] + pred) & 0xFF
        pixels.extend(row)
        prev = row
    return width, height, pixels


def test_neural_status_reports_model_and_backend(kiln):
    st = _status(kiln)
    assert st["backend"] == "cpu"
    assert st["model"] == "SimianLuo/LCM_Dreamshaper_v7"
    assert st["licence"] == "mit"
    assert st["model_revision"] == "a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5"
    assert st["runtime"] == "onnxruntime"
    assert len(st["files"]) == 10
    unet = [f for f in st["files"] if f["path"] == "unet/model.onnx_data"][0]
    assert unet["expected_bytes"] == 3438411520
    assert unet["expected_sha256"] == (
        "ef99ccc336de0e79f247fcb3d1398b3f3d1a02796916b88a351d7a83f570a31a")
    assert "fetch_neural.py" in st["fetch_hint"]
    assert st["safety_checker"] == "not run by this backend"


def test_neural_generate_param_validation(kiln, tmp_path):
    out = str(tmp_path / "x.png")
    with pytest.raises(OpFailed, match="prompt"):
        kiln.op({"op": "gen_neural_generate", "out": out})
    with pytest.raises(OpFailed, match="out"):
        kiln.op({"op": "gen_neural_generate", "prompt": "a cube"})
    with pytest.raises(OpFailed, match="multiples of 8"):
        kiln.op({"op": "gen_neural_generate", "prompt": "a cube",
                 "out": out, "width": 100})
    with pytest.raises(OpFailed, match="steps"):
        kiln.op({"op": "gen_neural_generate", "prompt": "a cube",
                 "out": out, "steps": 99})


def test_neural_generate_refuses_without_weights(binary, tmp_path):
    """Empty cache: named refusal, no file, no procedural fallback."""
    empty = tmp_path / "empty-cache"
    empty.mkdir()
    out = tmp_path / "should_not_exist.png"
    with Kiln(binary, env={"KILNZ_NEURAL_CACHE": str(empty)}) as k:
        st = _status(k)
        assert st["weights_present"] is False
        assert st["weights_ready"] is False
        with pytest.raises(OpFailed, match="weights missing|not built"):
            k.op({"op": "gen_neural_generate", "prompt": "a red cube texture",
                  "out": str(out), "width": 128, "height": 128, "steps": 2})
    assert not out.exists()


def _require_ready(kiln):
    st = _status(kiln)
    if not st["backend_built"]:
        pytest.skip("neural backend not built (ONNX Runtime absent at build "
                    "time); run tools/fetch_neural.py and rebuild")
    if not st["weights_present"]:
        pytest.skip("neural weights not in cache; run tools/fetch_neural.py "
                    f"(model_dir={st['model_dir']})")
    if st["mem_available_bytes"] < 3_000_000_000:
        pytest.skip(f"insufficient available memory for fp32 CPU inference: "
                    f"{st['mem_available_bytes'] // 1_000_000} MB available")
    return st


def _generate(kiln, out, seed):
    return kiln.op({
        "op": "gen_neural_generate",
        "prompt": "seamless rusty metal texture, top down",
        "negative_prompt": "blurry, watermark",
        "out": str(out),
        "seed": seed,
        "width": 128,
        "height": 128,
        "steps": 2,
        "guidance": 8.0,
        "timeout_s": 900,
    })["data"]


def test_neural_generate_real_inference_deterministic(kiln, tmp_path):
    _require_ready(kiln)
    kiln.timeout = 960
    out1 = tmp_path / "gen1.png"
    data = _generate(kiln, out1, seed=42)
    assert data["generated"] is True
    assert data["backend"] == "cpu"
    assert data["seed"] == 42
    assert data["steps"] == 2
    assert data["timesteps"] == [999, 499]
    assert data["latency_s"] > 0
    assert data["output_sha256"] == hashlib.sha256(out1.read_bytes()).hexdigest()
    assert data["weights_sha256"]["unet/model.onnx_data"].startswith("ef99ccc3")
    assert data["safety_checker"] == "not run by this backend"

    width, height, pixels = _png_pixels(out1)
    assert (width, height) == (128, 128)
    rgb = [pixels[i] for i in range(len(pixels)) if i % 4 != 3]
    mean = sum(rgb) / len(rgb)
    var = sum((v - mean) ** 2 for v in rgb) / len(rgb)
    assert math.sqrt(var) > 10, "generated image is degenerate (near-flat)"
    assert len(set(rgb)) > 64, "generated image has too few distinct values"

    # Same seed, same everything: byte-identical PNG.
    out2 = tmp_path / "gen2.png"
    _generate(kiln, out2, seed=42)
    assert out2.read_bytes() == out1.read_bytes()

    # Different seed: different image.
    out3 = tmp_path / "gen3.png"
    _generate(kiln, out3, seed=43)
    assert out3.read_bytes() != out1.read_bytes()

    # Provenance + job records landed in genpipe state.
    prov = kiln.op({"op": "gen_checkout_provenance", "action": "get",
                    "artifact": str(out1)})["data"]
    assert prov["provenance"]["licence"] == "mit"
    assert prov["provenance"]["seed"] == 42
