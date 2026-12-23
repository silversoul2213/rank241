# 05 · Answers

1. A complete operation might be present when the process dies before the caller receives its acknowledgment. Retrying an upsert uses the same public ID and can still create a new sequence.
2. The snapshot must be recoverable before the old log is discarded. If both are present, replay skips the sequences already covered by the snapshot.
3. An incomplete final read runs out of bytes at EOF. A complete frame with a failed checksum may contain corrupted data anywhere in its declared range and recovery stops with its offset.

The synced case exposes the new value. The partial case reopens on the earlier sequence, then truncates the tail before allowing the next mutation.
