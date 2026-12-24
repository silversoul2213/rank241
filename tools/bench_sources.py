"""Cache public, revision-pinned inputs after verifying their upstream identities."""

import hashlib
import json
import sys
import tarfile
import time
from pathlib import Path
from urllib.error import URLError
from urllib.request import Request, urlopen

CACHE = Path("data/cache")
LOCK = Path("bench/sources.json")
HNSW_URL = "https://codeload.github.com/nmslib/hnswlib/tar.gz/refs/tags/v0.8.0"
HNSW_DIGEST = "cf61d7dd8dc9bfba7f4abe0ed26698e90ac9f49a0badb2e1b0f3ba89b72cf3bb"


def verify(path, expected):
    if not path.is_file() or ("size" in expected and path.stat().st_size != expected["size"]):
        return False
    with path.open("rb") as source:
        if "sha256" in expected:
            return hashlib.file_digest(source, "sha256").hexdigest() == expected["sha256"]
        blob = hashlib.sha1(usedforsecurity=False)
        blob.update(f"blob {path.stat().st_size}\0".encode())
        while chunk := source.read(1024 * 1024):
            blob.update(chunk)
        return blob.hexdigest() == expected["git_blob"]


def acquire(path, url, expected):
    if verify(path, expected):
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".download")
    limit = expected.get("size", 1024 * 1024)
    for attempt in range(3):
        target = url if attempt == 0 else url + ("&" if "?" in url else "?") + f"rank241_retry={time.time_ns()}"
        try:
            with urlopen(Request(target, headers={"User-Agent": "Rank241 reproducible benchmark"}), timeout=45) as data:
                with temporary.open("wb") as output:
                    received = 0
                    while chunk := data.read(1024 * 1024):
                        received += len(chunk)
                        if received > limit:
                            raise RuntimeError(f"Download exceeded locked size for {path.name}")
                        output.write(chunk)
            if not verify(temporary, expected):
                raise RuntimeError(f"Digest or size mismatch for {path.name}")
            temporary.replace(path)
            print(f"Verified {path}", flush=True)
            return path
        except (URLError, TimeoutError) as error:
            if attempt == 2:
                raise RuntimeError(f"Fetch failed for {url}: {error}") from error
        finally:
            temporary.unlink(missing_ok=True)
    raise AssertionError("Download loop did not finish")


def hugging_face():
    lock = json.loads(LOCK.read_text())
    paths = {}
    for key, entry in lock.items():
        repo = entry["repository"].removeprefix("models/")
        revision = entry["revision"]
        local = CACHE / (repo.rsplit("/", 1)[-1] + "-" + revision[:12])
        for name, expected in entry["files"].items():
            acquire(local / name, f"https://huggingface.co/{repo}/resolve/{revision}/{name}?download=true", expected)
        paths[key] = local
    return paths, lock


def hnswlib():
    archive = acquire(CACHE / "hnswlib-v0.8.0.tar.gz", HNSW_URL, {"sha256": HNSW_DIGEST})
    with tarfile.open(archive, "r:gz") as tar:
        chosen = [member for member in tar.getmembers() if member.isfile() and
                  (member.name.startswith("hnswlib-0.8.0/hnswlib/") or member.name == "hnswlib-0.8.0/LICENSE")]
        tar.extractall(CACHE, chosen, filter="data")
    return CACHE / "hnswlib-0.8.0"


if __name__ == "__main__":
    if sys.argv[1:] == ["tickets"]:
        hugging_face()
    else:
        print(hnswlib())
