"""Decode the supplied Ninja-OS logo (640x320 RGB565), no network needed."""
import base64, hashlib, pathlib, sys, zlib
pixels = zlib.decompress(base64.b64decode(pathlib.Path(sys.argv[1]).read_bytes()))
assert len(pixels) == 640 * 320 * 2
assert hashlib.sha256(pixels).hexdigest() == "0f9f37f50af4535bb59bf7bc9e7d080ab0458584bc270fe5d5eb8903b57f8299"
pathlib.Path(sys.argv[2]).write_bytes(pixels)
