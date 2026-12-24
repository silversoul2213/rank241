# Clip transcript and visual description

Both versions use deterministic browser frames of the production replay.
Captions are visible in each frame. Separate WebVTT files contain the same
caption text. Playback is silent. Pauses in the graph trace illustrate steps.

## Main clip · 40 seconds

| Time | Visual and caption |
|---|---|
| 0–3 s | A blue crosshair marks the query. The teal block is filter B with 100 eligible points. The cutoff reads 40 and the ten result slots are empty. “100 match. Search returned zero.” |
| 3–8 s | Filter A moves the marked block around the same query, filling the ten slots. Switching back to B empties them at the same cutoff. Both filters keep 1% of the grid. |
| 8–14 s | At cutoff 240, the slots are empty. One more step puts ID 4958 in slot one. “The first match was 241st.” |
| 14–20 s | Cutoff 300 fills the tenth slot with ID 5059. Filter-first replays the 100-row posting scan and keeps the exact ten. |
| 20–27 s | A recorded HNSW graph trace shows explored edges. A different native smoke case focuses ID 2645. The ID is exact rank nine, absent from the shortlist, and never scored in the base layer. |
| 27–34 s | Held-out query ticket-test-0012 shows five returned IDs and the ten exact filtered neighbors. The first missing ID, 101, is beyond cutoff 10. |
| 34–40 s | The closing card gives the local replay address, the explanation command and the author, Somil Agrawal. “Try the case. Change the cutoff.” |

## Short clip · 14 seconds

The first three seconds show the empty slots with filter B. Over the next four
seconds, A fills all ten and B empties them at cutoff 40. Two seconds show the
empty slots at 240. ID 4958 appears at 241 and stays for three seconds.
Filter-first fills the slots in the final two seconds.

## Run the case on your machine

Start the packaged loopback preview with `make release-preview` and open
`http://127.0.0.1:4174/rank241/`. For the exact CLI evidence, first run
`make build fixtures` in the checkout and then run

```sh
build/release/rank241 explain --fixture grid --request fixtures/query-b.json --out out/case-b
```
