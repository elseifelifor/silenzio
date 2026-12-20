# pro_aim_extract

Go tool that turns professional CS2 demos into a target-selection dataset for the
runtime ranker (`CS2/Include/Silenzio/Nn/TargetRanker.h`). It is an offline tool:
the game never runs this code and the extractor is not linked into Silenzio.

## What it extracts

For every sampled tick (default every 2 ticks in the checked-in dataset), every alive
pro holding a gun and not flashed is considered. Every **visible** enemy - i.e. an enemy
whose `m_bSpottedByMask` bit is set for that shooter - inside the training aim cone
(30 degrees for the checked-in dataset) becomes one candidate row with the same eight
features the runtime ranker receives after `EncodeRanker`:

| JSON `feat` | runtime field | raw extraction value |
|---:|---|---|
| 0 | `distNorm` | angular offset from crosshair / training cone (1.0 = cone edge) |
| 1 | `depth` | forward distance along view direction, game units |
| 2 | `health` | candidate health |
| 3 | `distance` | metres from shooter to candidate head |
| 4 | `spottedAgeMs` | 0 when the candidate is spotted at snapshot time |
| 5 | `bonesOk` | 1 (demo positions are real player positions) |
| 6 | `speed` | horizontal candidate speed, units/s |
| 7 | `candidates` | number of candidates in this snapshot |

The label is `1` when the pro shooter damages that candidate strictly after the
snapshot tick and within 250 ms (16 ticks at 64 tick), otherwise `0`. Snapshots are
grouped by `sample` (one candidate set); the trainer splits by `match` (all parts of a
series stay in the same fold).

Two approximations are intentional because a demo has no local client projection:
`distNorm` uses angular offset divided by the extraction cone instead of screen pixels
divided by the runtime aimbot FOV, and `spottedAgeMs` is always 0. The visibility gate
is the same spotted-by-shooter bit the runtime uses; enemies that are not spotted by
the shooter are never emitted.

## Data source

The checked-in dataset `CS2/Tools/ranker_data/ranker_pro.jsonl` was extracted from 24
professional CS2 demo files (18 matches, 1.35 GB of demos total) downloaded from the
public `cs2povarchive/cs2-demos` and `aldigobbler/cs2demos` Hugging Face datasets,
mostly IEM Cologne 2026 series plus other 2026 professional matches. The source file
names are recorded in the `demo` / `match` fields of every row.

## Build

Requires Go 1.24+ and `github.com/markus-wa/demoinfocs-golang/v4` at the pinned commit
in `go.mod`:

```sh
go build -o pro_aim_extract .
```

## Run

```sh
./pro_aim_extract --out C:/silenzio/CS2/Tools/ranker_data/ranker_pro.jsonl \
  --fov 30 --sample-step 2 --window-ms 250 demo1.dem demo2.dem ...
```

Checked-in dataset output:

```
24 demos, 10122 candidate sets, 10598 candidate rows,
3667 positives (34.6%), 424 sets with >1 candidate, 166 positive multi-candidate sets
```

Train/validate the ranker from the repository root:

```sh
cmake --build build --target ranker_train
cmake --build build --target run_ranker_train
```

`ranker_train` performs grouped K-fold validation by match, applies Platt scaling to
the training logits, reports the exact runtime decision (use the model when its best
score reaches `--threshold`, otherwise fall back to nearest), and only rewrites
`CS2/Include/Silenzio/Nn/NnWeightsRanker.h` when the held-out model beats the nearest
baseline on both all multi-candidate sets and positive multi-candidate sets, with
AUC > 0.5.

Checked-in 6-fold out-of-fold result (default seed and `--threshold 0.45`):

```
candidate sets with >1 candidate: 424 (ranker used on 128)
top-1 hit accuracy (all multi sets):      model 0.3184  nearest 0.3113
top-1 hit accuracy (positive multi sets): model 0.8133  nearest 0.7952  (166 sets)
row AUC:      0.6231
row log loss: 0.6438
```
