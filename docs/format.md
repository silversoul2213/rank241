# Durable storage format v1

One directory holds `LOCK`, `settings.r241`, `wal.r241` and an optional `snapshot.r241`. An exclusive nonblocking POSIX lock on the lock file lasts through recovery and all commands in that session. A persistent command opens an existing initialized directory. Settings come from its metadata.

All integers and raw float32 bits are little-endian. Checksums use reflected CRC32C with polynomial `0x82f63b78`, initial value `0xffffffff` and final XOR `0xffffffff`. The test vector `123456789` produces `0xe3069283`.

| Record | Fields in byte order |
|---|---|
| 40-byte metadata | 8-byte `R241META` magic, u16 version, u8 metric, u8 diversification flag, u32 dimension, u32 M, u32 construction breadth, u32 graph algorithm version, u64 seed, u32 CRC over the first 36 bytes |
| 24-byte WAL header | 8-byte `R241LOG1` magic, u64 base sequence, u32 metadata CRC, u32 CRC over the first 20 bytes |
| 24-byte frame header | 4-byte `R241` magic, u16 version, u16 zero flags, u64 mutation sequence, u32 payload length, u32 CRC over the first 20 bytes |
| Frame continuation | The declared operation payload followed by its u32 CRC |
| Snapshot header | 8-byte `R241SNAP` magic, 40-byte settings, u64 included sequence, u64 live record count |
| Snapshot continuation | A u32 length and upsert payload per live record in ascending public ID order. A final u32 CRC covers the header and all length-prefixed records. |

An operation payload starts with a u8 opcode and u64 public ID. Opcode 1 is upsert. The vector has the fixed dimension from metadata, followed by a u8 tag count and one u8 byte length plus bytes per tag. Opcode 2 is erase and ends after the ID. Payloads are at most 18,474 bytes. The reader validates lengths and checksums before accepting records. It verifies ascending snapshot IDs, bounded fields and consecutive WAL sequences.

## Write and checkpoint ordering

1. Validate and reserve the row, ID entry and postings. Append the frame and sync the WAL. Apply it to the live collection and update the graph before acknowledging.
2. During a checkpoint, write and sync a temporary snapshot. Rename it into the directory and sync the directory.
3. Write and sync a temporary WAL whose first allowable frame has sequence S+1. Rename it into place, sync the directory and reopen the file descriptor.

An I/O or apply failure makes the current session require reopen. A complete unacknowledged record can appear on reopen. Loads and batches sync each mutation. Temporary files from an interrupted checkpoint can be replaced on the next checkpoint.

## Recovery

Read the installed snapshot first. The WAL header's base sequence identifies the snapshot required for an already-rotated log. Verify all complete frames, skipping apply for sequences already in the snapshot. Truncate an incomplete final frame to the last verified byte under the lock and sync the truncation. Complete checksum failures, sequence gaps and incompatible settings stop recovery with diagnostics.

Rebuild the live store, postings and graph in public ID order before serving a reopened process. This can change approximate results relative to insertion-time topology. Exact live state and mutation sequence are preserved. During a session, `rebuild` can drop old graph slots and issue a new fingerprint.

The restart suite exercises process death on the local APFS filesystem. Directory sync is attempted on the platform and reported when a checkpoint encounters an unsupported directory sync. Sudden power loss, controller caches and network filesystems remain outside the measured failure model. The ordering follows write-ahead recovery and accounts for interruptions during publication. [PostgreSQL WAL introduction](https://www.postgresql.org/docs/current/wal-intro.html), [SQLite atomic commit](https://sqlite.org/atomiccommit.html)
