# Clip transcript and visual description

Both versions use deterministic browser frames of the production replay.
Captions are visible in each frame. Separate WebVTT files contain the same
caption text. Playback is silent. Pauses in the graph trace illustrate steps.

## Main clip · 40 seconds

| Time | Visual and caption |
|---|---|
| 0–3 s | A blue crosshair marks the query. Filter B highlights 100 eligible points. The cutoff reads 40 and ten result slots are empty. |
| 3–7 s | Filter A fills ten slots for the same query and cutoff. Switching back to B empties them. Both match 100 records. |
| 7–13 s | At cutoff 240, the slots stay empty. One more step puts ID 4958 in slot one. |
| 13–19 s | Cutoff 300 fills slot ten with ID 5059. Filter-first scores the 100 eligible records and finds the exact ten. |
| 19–27 s | The recorded grid HNSW case shows trace edges. The smoke graph case focuses ID 2645 at exact rank nine. HNSW never scored it at layer zero. |
| 27–31 s | One held-out BANKING77 ticket returns five of ten. The panel lists the exact filtered neighbors. |
| 31–36 s | The article reports 4,979 yield decisions with zero route changes. Exact postings had lower p95 on the two held-out slices. |
| 36–40 s | The end card gives the author's name and the local preview command. |

## Short clip · 15 seconds

The first three seconds show the empty slots with filter B at 40. The cutoff
steps toward 240, where the tray stays empty. At 241, ID 4958 takes the first
slot. At 300, ID 5059 fills the tenth. The cutoff returns to 40 and filter-first
recovers the exact ten.

## Run the case on your machine

Start the packaged loopback preview with `make release-preview` and open
`http://127.0.0.1:4174/rank241/`. For the exact CLI evidence, first run
`make build fixtures` in the checkout and then run

```sh
build/release/rank241 explain --fixture grid --request fixtures/query-b.json --out out/case-b
```
