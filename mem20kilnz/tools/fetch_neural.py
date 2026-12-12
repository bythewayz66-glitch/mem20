#!/usr/bin/env python3
"""Fetch the Kilnz neural backend: ONNX Runtime + LCM weights.

v4.5 slice 6 (Jesse, Dec 11 2026: real CPU inference behind
Family L). Downloads, with pinned SHA-256 verification:

- ONNX Runtime 1.20.1 linux-x64 (MIT) into
  mem20kilnz/engine/third_party/onnxruntime (gitignored). The
  engine Makefile links it when present; rebuild after fetching.
- SimianLuo/LCM_Dreamshaper_v7 at revision
  a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5 (MIT licence) ONNX
  weights + tokenizer into the neural cache
  ($KILNZ_NEURAL_CACHE or ~/.cache/kilnz/neural), 4.1 GB total.
  Weights are never committed to git.

Every file is hash-verified against the manifest below (the same
table gen_neural_generate checks before running). A file already
present with the right hash is skipped, so re-running resumes.
Downloads go to a .part file and are renamed only after the hash
matches, so an interrupted fetch never leaves a corrupt weight
that looks complete.

Usage:
  python3 mem20kilnz/tools/fetch_neural.py [--check] [--runtime-only]
                                           [--weights-only]
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
import tarfile
import urllib.request
from pathlib import Path

ORT_VERSION = "1.20.1"
ORT_URL = (
    "https://github.com/microsoft/onnxruntime/releases/download/"
    f"v{ORT_VERSION}/onnxruntime-linux-x64-{ORT_VERSION}.tgz"
)
ORT_SHA256 = "67db4dc1561f1e3fd42e619575c82c601ef89849afc7ea85a003abbac1a1a105"

MODEL_ID = "SimianLuo/LCM_Dreamshaper_v7"
MODEL_REVISION = "a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5"
MODEL_BASE = f"https://huggingface.co/{MODEL_ID}/resolve/{MODEL_REVISION}"

# rel_path, bytes, sha256 — measured from the pinned revision
# (HuggingFace LFS object ids for the ONNX files, direct hashing
# for the small files). Keep in sync with engine/src/scene/neural.cpp.
WEIGHTS = [
    ("tokenizer/vocab.json", 1059962,
     "e089ad92ba36837a0d31433e555c8f45fe601ab5c221d4f607ded32d9f7a4349"),
    ("tokenizer/merges.txt", 524619,
     "9fd691f7c8039210e0fced15865466c65820d09b63988b0174bfe25de299051a"),
    ("scheduler/scheduler_config.json", 539,
     "53b92058338ac5bee0713c90078f5ae113fe4372ee4d0b728dc5ca6b02f10482"),
    ("text_encoder/config.json", 610,
     "52ecba4b372628a36c2f81ebb44168c4684c916e8379ecf7165d61746c326794"),
    ("text_encoder/model.onnx", 492588002,
     "767d3fad6f9d5c0067f420f7227cb2b9816b6237216d35dcad006bcad9a1f65c"),
    ("unet/config.json", 1734,
     "49af23f70a2c86813bf1840421207a5269f27b0cd00f26585957e18595cfb816"),
    ("unet/model.onnx", 1951153,
     "01c5869bc7cbf3fef1ec4a40415b1798860bb4bff4798bbef3c53e2f681471dd"),
    ("unet/model.onnx_data", 3438411520,
     "ef99ccc336de0e79f247fcb3d1398b3f3d1a02796916b88a351d7a83f570a31a"),
    ("vae_decoder/config.json", 651,
     "227351a7b39cccf60b28d965af26cc0204a80a84a59f367df57b9ad5bdd27c59"),
    ("vae_decoder/model.onnx", 198093688,
     "0ea3df9f76ff9de5cea29106f246bf9b71297d418b013404f91dae5a0ddba98e"),
]


def sha256_of(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def cache_dir() -> Path:
    env = os.environ.get("KILNZ_NEURAL_CACHE")
    if env:
        return Path(env)
    return Path.home() / ".cache" / "kilnz" / "neural"


def model_dir() -> Path:
    return cache_dir() / "lcm-dreamshaper-v7"


def runtime_dir() -> Path:
    return (Path(__file__).resolve().parent.parent
            / "engine" / "third_party" / "onnxruntime")


def download(url: str, dest: Path, expected_sha256: str, expected_bytes: int) -> bool:
    """Download dest with hash verification. True when dest is verified."""
    if dest.exists() and dest.stat().st_size == expected_bytes:
        if sha256_of(dest) == expected_sha256:
            print(f"  ok (already present, hash verified): {dest.name}")
            return True
        print(f"  hash mismatch on existing {dest}; re-downloading")
    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_suffix(dest.suffix + ".part")
    print(f"  downloading {url}")
    print(f"    -> {dest} ({expected_bytes / 1e6:.1f} MB)")
    req = urllib.request.Request(url, headers={"User-Agent": "kilnz-fetch-neural"})
    got = 0
    with urllib.request.urlopen(req) as resp, open(part, "wb") as f:
        while True:
            chunk = resp.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)
            got += len(chunk)
            if expected_bytes > 50_000_000:
                print(f"\r    {got / 1e6:.0f} / {expected_bytes / 1e6:.0f} MB",
                      end="", flush=True)
    if expected_bytes > 50_000_000:
        print()
    digest = sha256_of(part)
    if digest != expected_sha256:
        part.unlink(missing_ok=True)
        print(f"  ERROR: sha256 mismatch for {dest.name}: got {digest}, "
              f"expected {expected_sha256}; partial file deleted")
        return False
    part.rename(dest)
    print(f"  verified: {dest.name}")
    return True


def fetch_runtime(check_only: bool) -> bool:
    dest = runtime_dir()
    header = dest / "include" / "onnxruntime_cxx_api.h"
    lib = dest / "lib" / "libonnxruntime.so"
    if header.exists() and lib.exists():
        version = (dest / "VERSION_NUMBER").read_text().strip() \
            if (dest / "VERSION_NUMBER").exists() else "?"
        print(f"ONNX Runtime present: {dest} (version {version})")
        return version == ORT_VERSION
    if check_only:
        print(f"ONNX Runtime MISSING: {dest}")
        return False
    print(f"Fetching ONNX Runtime {ORT_VERSION} (MIT) from {ORT_URL}")
    tgz = dest.parent / f"onnxruntime-{ORT_VERSION}.tgz"
    if not download(ORT_URL, tgz, ORT_SHA256, 6191581):
        return False
    dest.mkdir(parents=True, exist_ok=True)
    with tarfile.open(tgz, "r:gz") as tar:
        for member in tar.getmembers():
            parts = Path(member.name).parts
            if len(parts) < 2:
                continue
            member.name = str(Path(*parts[1:]))
            tar.extract(member, dest, filter="data")
    tgz.unlink(missing_ok=True)
    ok = header.exists() and lib.exists()
    print(f"ONNX Runtime installed: {dest}" if ok else "ERROR: extraction incomplete")
    return ok


def fetch_weights(check_only: bool) -> bool:
    print(f"Model {MODEL_ID}@{MODEL_REVISION} (MIT) -> {model_dir()}")
    all_ok = True
    for rel, size, digest in WEIGHTS:
        dest = model_dir() / rel
        if check_only:
            present = dest.exists() and dest.stat().st_size == size
            verified = present and sha256_of(dest) == digest
            print(f"  {'verified' if verified else 'MISSING/BAD'}: {rel}")
            all_ok = all_ok and verified
        else:
            all_ok = download(f"{MODEL_BASE}/{rel}", dest, digest, size) and all_ok
    return all_ok


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true",
                    help="verify presence + hashes, download nothing")
    ap.add_argument("--runtime-only", action="store_true")
    ap.add_argument("--weights-only", action="store_true")
    args = ap.parse_args()

    ok = True
    if not args.weights_only:
        ok = fetch_runtime(args.check) and ok
    if not args.runtime_only:
        ok = fetch_weights(args.check) and ok
    if ok and not args.check:
        print("\nDone. Rebuild the engine to link the neural backend:")
        print("  make -C mem20kilnz/engine clean && make -C mem20kilnz/engine -j4")
        print("Then check with the gen_neural_status op.")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
