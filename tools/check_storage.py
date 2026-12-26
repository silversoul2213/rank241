"""Exercise native recovery in scratch databases and synchronized subprocesses."""

import json
import os
import platform
import random
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

from fixtures import write_lines

OUT = Path("artifacts/phase-05")
WAL = "wal.r241"
SNAPSHOT = "snapshot.r241"
APPEND = ["before_append", "partial_append", "after_append", "after_sync", "after_apply", "before_ack", "after_ack"]
CHECKPOINT = ["snapshot_synced", "snapshot_renamed", "snapshot_published", "wal_replacement_synced",
              "wal_replacement_renamed", "wal_replacement_published"]


def cli_run(cli, *args, operations=None, code=0):
    request = None if operations is None else "".join(json.dumps(op) + "\n" for op in operations)
    result = subprocess.run([cli, *map(str, args)], input=request, text=True, capture_output=True, timeout=40)
    assert result.returncode == code, (args, result.returncode, result.stdout, result.stderr)
    if code:
        return json.loads(result.stderr.splitlines()[-1])
    rows = [json.loads(line) for line in result.stdout.splitlines()]
    return rows if operations is not None else rows[0]


def u(i, x, y, tag="A"):
    return {"op": "upsert", "id": i, "vector": [x, y], "tags": [tag] if tag else []}


def e(i):
    return {"op": "erase", "id": i}


def model(operations):
    state = {}
    sequence = 0
    snapshots = [(state.copy(), sequence)]
    for op in operations:
        if op["op"] == "upsert":
            state[op["id"]] = (op["vector"], op["tags"])
            sequence += 1
        elif op["op"] == "erase" and op["id"] in state:
            del state[op["id"]]
            sequence += 1
        snapshots.append((state.copy(), sequence))
    return snapshots


def worker_input(operations):
    lines = []
    for op in operations:
        if op["op"] == "upsert":
            x, y = op["vector"]
            tag = next(iter(op["tags"]), "-")
            lines.append(f"u {op['id']} {x} {y} {tag}\n")
        elif op["op"] == "erase":
            lines.append(f"e {op['id']}\n")
        else:
            lines.append("c\n")
    return "".join(lines).encode()


def await_stop(process):
    deadline = time.monotonic() + 15
    partial = b""
    acknowledgments = []
    while time.monotonic() < deadline:
        ready, _, _ = select.select([process.stdout], [], [], max(0, deadline - time.monotonic()))
        if not ready:
            break
        data = os.read(process.stdout.fileno(), 4096)
        if not data:
            raise AssertionError(process.stderr.read().decode())
        partial += data
        while b"\n" in partial:
            line, partial = partial.split(b"\n", 1)
            kind, first, second = line.decode().split()
            if kind == "STOP":
                return first, int(second), acknowledgments
            assert kind == "ACK"
            acknowledgments.append((int(first), int(second)))
    raise AssertionError("The worker did not reach the requested boundary")


def examine(cli, database, ids):
    results = cli_run(cli, "batch", "--db", database, "--input", "-",
                      operations=[{"op": "get", "id": i} for i in sorted(ids)] + [{"op": "stats"}])
    state = {row["id"]: (row["vector"], row["tags"]) for row in results[:-1] if row["found"]}
    return (state, results[-1]["sequence"]), results[-1]


def kill_trial(cli, worker, template, seed, boundary):
    rng = random.Random(seed)
    operations = [u(10001, rng.randrange(10), rng.randrange(10), "old"),
                  u(10002, rng.randrange(10), 4), e(10002),
                  u(rng.randrange(10003, 10012), 1, rng.randrange(10))]
    operations.append({"op": "checkpoint"} if boundary in CHECKPOINT else u(10001, 58, 49, "new"))
    snapshots = model(operations)
    with tempfile.TemporaryDirectory(prefix="restart ", dir=OUT) as directory:
        database = Path(directory) / "database"
        shutil.copytree(template, database)
        with subprocess.Popen([str(worker), str(database), boundary, str(len(operations)), "kill"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
            try:
                child.stdin.write(worker_input(operations))
                child.stdin.close()
                stage, sequence_at_stop, ack = await_stop(child)
                assert stage == boundary
            finally:
                child.kill()
                assert child.wait(timeout=10) == -9
        for i, (ordinal, sequence) in enumerate(ack, 1):
            assert ordinal == i and sequence == snapshots[ordinal][1]
        accepted = len(ack)
        latest = snapshots[-1]
        if boundary in ("before_append", "partial_append"):
            legal = [snapshots[accepted]]
        elif boundary == "after_append":
            legal = [snapshots[accepted], latest]
        else:
            legal = [latest]
        ids = {op["id"] for op in operations if "id" in op}
        recovered, stats = examine(cli, database, ids)
        assert recovered in legal, (boundary, seed, accepted, recovered, legal)
        if boundary == "partial_append":
            assert stats["truncated_tail_bytes"] > 0
        latest_committed_id = 20000 + seed
        after = cli_run(cli, "batch", "--db", database, "--input", "-", operations=[u(latest_committed_id, 1, 2)])
        persisted = cli_run(cli, "get", "--db", database, "--id", latest_committed_id)
        assert persisted["found"] and after[0]["sequence"] == persisted["sequence"] == recovered[1] + 1
        return {"seed": seed, "boundary": boundary, "acknowledged": ack, "sequence_at_stop": sequence_at_stop,
                "sequence_after_reopen": recovered[1], "truncated_tail_bytes": stats["truncated_tail_bytes"],
                "id_10001": recovered[0][10001], "post_recovery_sequence": persisted["sequence"]}


def frames(data):
    offset = 24
    while offset < len(data):
        magic, version, flags, sequence, length, _ = struct.unpack_from("<4sHHQII", data, offset)
        assert (magic, version, flags) == (b"R241", 1, 0)
        end = offset + 24 + length + 4
        yield offset, end, sequence
        offset = end


def corruptions(cli, worker, template):
    with tempfile.TemporaryDirectory(prefix="corruption ", dir=OUT) as directory:
        root = Path(directory)
        pristine = root / "pristine"
        shutil.copytree(template, pristine)
        operations = [u(10001, 1, 2), u(10002, 2, 3, "baseline"), u(10003, 3, 4)]
        cli_run(cli, "batch", "--db", pristine, "--input", "-", operations=operations)
        clean = (pristine / WAL).read_bytes()
        boundaries = list(frames(clean))
        first, middle, final = boundaries
        span = final[1] - final[0]
        for length in range(span):
            database = root / f"truncated-{length}"
            shutil.copytree(pristine, database)
            (database / WAL).write_bytes(clean[:final[0] + length])
            recovered, stats = examine(cli, database, {10001, 10002, 10003})
            assert recovered == model(operations[:2])[-1]
            assert stats["truncated_tail_bytes"] == length
            assert (database / WAL).stat().st_size == final[0]
            cli_run(cli, "batch", "--db", database, "--input", "-", operations=[u(10004, 4, 5)])
            assert cli_run(cli, "get", "--db", database, "--id", 10004)["sequence"] == 3

        def edit(byte_offset):
            altered = bytearray(clean)
            altered[byte_offset] ^= 0x20
            return altered

        corruptions = {
            "bad_version": (edit(first[0] + 4), "invalid_wal_frame"),
            "bad_header_crc": (edit(middle[0] + 20), "invalid_wal_frame"),
            "bad_payload_crc": (edit(final[1] - 1), "wal_payload_checksum"),
            "interior_payload_crc": (edit(middle[0] + 24), "wal_payload_checksum"),
            "missing_sequence": (clean[:middle[0]] + clean[middle[1]:], "wal_sequence_gap"),
        }
        for name, (data, code) in corruptions.items():
            database = root / name
            shutil.copytree(pristine, database)
            (database / WAL).write_bytes(data)
            failure = cli_run(cli, "stats", "--db", database, code=3)
            assert failure["code"] == code and "offset" in failure

        damaged = root / "checkpointed"
        shutil.copytree(pristine, damaged)
        checkpoint = cli_run(cli, "checkpoint", "--db", damaged)
        assert checkpoint["wal_bytes"] == 24 and checkpoint["snapshot_bytes"] > 64
        snapshot = damaged / SNAPSHOT
        raw = snapshot.read_bytes()
        snapshot.write_bytes(raw[:-1] + bytes([raw[-1] ^ 1]))
        assert cli_run(cli, "stats", "--db", damaged, code=3)["code"] == "invalid_snapshot"
        snapshot.rename(damaged / "snapshot.offline")
        assert cli_run(cli, "stats", "--db", damaged, code=3)["code"] == "invalid_wal_header"
        snapshot.write_bytes(raw)
        assert examine(cli, damaged, {10001, 10002, 10003})[0] == model(operations)[-1]

        disk = root / "disk-full"
        shutil.copytree(template, disk)
        run = subprocess.run([str(worker), str(disk), "partial_append", "2", "disk_full"],
                             input=worker_input(operations[:2]), capture_output=True, timeout=12)
        assert run.returncode == 3 and b"disk_full" in run.stderr and b"POISONED 1" in run.stdout
        assert examine(cli, disk, {10001, 10002})[0] == model(operations[:1])[-1]
        cli_run(cli, "batch", "--db", disk, "--input", "-", operations=[u(10004, 4, 5)])
        assert cli_run(cli, "get", "--db", disk, "--id", 10004)["found"]

        with subprocess.Popen([str(worker), str(disk), "opened", "0", "kill"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
            try:
                assert await_stop(child)[0] == "opened"
                assert cli_run(cli, "stats", "--db", disk, code=3)["code"] == "database_locked"
            finally:
                child.kill()
                child.wait(timeout=10)
        assert cli_run(cli, "stats", "--db", disk)["live"] == 2
    return span


def rebuild_observations(cli, template):
    with tempfile.TemporaryDirectory(prefix="rebuild ", dir=OUT) as directory:
        database = Path(directory) / "database"
        shutil.copytree(template, database)
        base = [u(i, i % 9, i // 9) for i in range(180)]
        changes = [u(i, i % 9, i // 9) for i in range(100)]
        query = {"op": "query", "k": 10, "vector": [1.1, 3.2], "tag": "A",
                 "plan": "graph_post", "limit": 10, "ef_search": 10}
        exact = {**query, "plan": "exact_filtered"}
        operations = [*base, *changes, {"op": "stats"}, query, exact, {"op": "rebuild"}, query, exact, {"op": "checkpoint"}]
        responses = cli_run(cli, "batch", "--db", database, "--input", "-", operations=operations)
        before, before_graph, before_exact, after, after_graph, after_exact, checkpoint = responses[-7:]
        reopened = cli_run(cli, "stats", "--db", database)
        assert before["dead"] == len(changes) and after["dead"] == reopened["dead"] == 0
        assert before["dataset_fingerprint"] == after["dataset_fingerprint"] == reopened["dataset_fingerprint"]
        assert before["graph_fingerprint"] != after["graph_fingerprint"] == reopened["graph_fingerprint"]
        truth = {hit["id"] for hit in before_exact["hits"]}
        assert before_exact["hits"] == after_exact["hits"]
        quality = lambda row: len(truth.intersection(hit["id"] for hit in row["hits"])) / len(truth)
        return {"before": before, "after": after, "checkpoint": checkpoint, "reopened": reopened,
                "before_recall": quality(before_graph), "after_recall": quality(after_graph),
                "before_graph": before_graph, "after_graph": after_graph}


def persistent_commands(cli, template):
    with tempfile.TemporaryDirectory(prefix="persistent commands ", dir=OUT) as directory:
        root = Path(directory)
        database = root / "load's database"
        shutil.copytree(template, database)
        loaded = cli_run(cli, "load", "--db", database, "--input", "fixtures/tiny.jsonl")
        assert loaded["loaded"] == loaded["sequence"] == 3
        assert loaded["mode"] == "durable_sync_per_row"
        query = {"vector": [0, 0], "k": 2, "tag": "tie", "plan": "exact_filtered"}
        request = root / "request.json"
        request.write_text(json.dumps(query), encoding="utf-8")
        result = cli_run(cli, "query", "--db", database, "--request", request)
        assert [hit["id"] for hit in result["hits"]] == [3, 9]
        assert result["mode"] == "durable_sync_per_row" and result["generation"] == 1
        case = root / "case"
        cli_run(cli, "explain", "--db", database, "--request", request, "--out", case, "--assert", "quality")
        assert cli_run(cli, "check", "--db", database, "--case", case)["ok"]
        requests = root / "audit.jsonl"
        write_lines(requests, [{**query, "query_id": "ties", "returned_ids": [3, 9]}])
        audit = cli_run(cli, "audit", "--db", database, "--input", requests, "--out", root / "audit",
                        "--manifest", case / "case.json")
        assert audit["verified"] == 1
        replay = subprocess.run(["sh", "-c", audit["worst"]["replay_command"]],
                                capture_output=True, text=True, check=True, timeout=10)
        assert json.loads(replay.stdout)["hits"] == result["hits"]


def reopened_versions(cli, template):
    with tempfile.TemporaryDirectory(prefix="reopened versions ", dir=OUT) as directory:
        database = Path(directory) / "database"
        shutil.copytree(template, database)
        cli_run(cli, "batch", "--db", database, "--input", "-", operations=[
            u(9, 0, 0, "old"), u(11, 2, 0, "deleted"),
        ])
        cli_run(cli, "batch", "--db", database, "--input", "-", operations=[u(9, 3, 0, "new"), e(11)])
        for checkpointed in (False, True):
            if checkpointed:
                cli_run(cli, "checkpoint", "--db", database)
            state, stats = examine(cli, database, {9, 11})
            assert state == ({9: ([3.0, 0.0], ["new"])}, 4) and stats["dead"] == 0
            query = {"op": "query", "vector": [0, 0], "k": 2}
            responses = cli_run(cli, "batch", "--db", database, "--input", "-", operations=[
                {**query, "tag": "old"}, {**query, "tag": "deleted"},
                {**query, "plan": "graph_post", "limit": 2, "ef_search": 3},
            ])
            assert all(row["eligible_count"] == 0 and row["hits"] == [] for row in responses[:2])
            assert [(hit["id"], hit["distance"]) for hit in responses[2]["hits"]] == [(9, 9.0)]


def main():
    cli = sys.argv[1]
    worker = Path(cli).with_name("rank241_crash_worker")
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="storage baseline ", dir=OUT) as directory:
        template = Path(directory) / "empty"
        cli_run(cli, "init", "--db", template, "--dim", "2", "--metric", "l2sq", "--seed", "241")
        demo = "--demo" in sys.argv
        boundaries = ["partial_append", "after_sync"] if demo else (APPEND + CHECKPOINT) * 10
        trials = [kill_trial(cli, worker, template, 241 + index, boundary) for index, boundary in enumerate(boundaries)]
        write_lines(OUT / ("crash-demo.jsonl" if demo else "restart-trials.jsonl"), trials)
        print(f"{len(trials)} synchronized process kills passed.", flush=True)
        if demo:
            return
        bytes_tested = corruptions(cli, worker, template)
        persistent_commands(cli, template)
        reopened_versions(cli, template)
        stats = rebuild_observations(cli, template)
        evidence = {"platform": platform.platform(), "boundaries": dict(Counter(row["boundary"] for row in trials)),
                    "restart_trials": len(trials), "final_record_truncations": bytes_tested, "rebuild": stats}
        (OUT / "recovery-summary.json").write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
        print(f"All {bytes_tested} final-record truncations, corruptions, lock and disk-full cases passed.")
        print(f"Rebuild removed {stats['before']['dead']} stale slots. Recall "
              f"{stats['before_recall']:.3f} before and {stats['after_recall']:.3f} after.")


if __name__ == "__main__":
    main()
