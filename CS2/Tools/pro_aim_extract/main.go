// Silenzio — pro_aim_extract: builds a pro-player target-selection dataset from CS2 demos.
//
// For every sampled tick (default every 4 ticks = 62.5 ms) and every alive pro holding a
// gun and not flashed, all *visible* enemies (spotted by that player via m_bSpottedByMask)
// inside the training aim cone (default 15 deg) become candidate rows.  Features are the
// same 8 numbers the runtime TargetRanker uses (see Nn.h EncodeRanker):
//
//	distNorm, depth, health, distance, spottedAgeMs, bonesOk, speed, candidates
//
// distNorm is angular offset from the crosshair divided by the training cone (15 deg):
// the demo has no exact screen pixel radius, so this is the angular proxy for the
// runtime "screen distance / aimbot FOV radius" feature.
// Label = 1 when the shooter damages that candidate strictly after the snapshot and
// within 250 ms (one 64-tick window = 16 ticks).
//
// Output JSONL (one candidate per line):
//
//	{"group":12,"sample":345,"demo":"match-m1-map","match":"match","round":3,
//	 "tick":1234,"label":1,"shooter":"donk","weapon":"AK-47","feat":[0.12,0.31,...]}
//
// `group` is unique per (demo, round); `sample` is unique per observed candidate set.
// The trainer splits by MATCH (all parts of a series stay in one fold) and never by row.
//
// Build (Go 1.24+; needs github.com/markus-wa/demoinfocs-golang/v4 >= 4.5.2):
//
//	go build -o pro_aim_extract .
//
// Run:
//
//	pro_aim_extract --out ranker_pro.jsonl --fov 15 --window-ms 250 demo1.dem demo2.dem ...
package main

import (
	"bufio"
	"encoding/json"
	"flag"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strings"

	dem "github.com/markus-wa/demoinfocs-golang/v4/pkg/demoinfocs"
	"github.com/markus-wa/demoinfocs-golang/v4/pkg/demoinfocs/common"
	"github.com/markus-wa/demoinfocs-golang/v4/pkg/demoinfocs/events"
)

const (
	eyeHeight   = 64.0 // CS2 standing eye/head height above m_vecAbsOrigin (units)
	metersPerU  = 0.0254
	aimFeatureN = 8
)

type HurtEvent struct {
	Tick       int
	AttackerID int
	VictimID   int
	Damage     int
}

type CandidateRow struct {
	Group   int                  `json:"group"`
	Sample  int                  `json:"sample"`
	Demo    string               `json:"demo"`
	Match   string               `json:"match"`
	Round   int                  `json:"round"`
	Tick    int                  `json:"tick"`
	Label   int                  `json:"label"`
	Shooter string               `json:"shooter"`
	Weapon  string               `json:"weapon"`
	Feat    [aimFeatureN]float64 `json:"feat"`
}

type pendingRow struct {
	row       CandidateRow
	shooterID int
	victimID  int
}

type snapshot struct {
	group     int
	sample    int
	demo      string
	match     string
	round     int
	tick      int
	shooter   string
	weapon    string
	shooterID int
	candIDs   []int
	candFeat  [][aimFeatureN]float64
}

// matchKey strips the map/part suffix: "sharks-vs-legacy-m1-anubis-p3" -> "sharks-vs-legacy",
// "b8-vs-tyloo-mirage-p1" -> "b8-vs-tyloo". All parts of one series stay in one fold.
var matchSuffix = regexp.MustCompile(`-(m\d+-)?(ancient|anubis|cache|dust2|inferno|mirage|nuke|overpass|train|vertigo)(-p\d+)?$`)

func matchKey(demo string) string {
	return matchSuffix.ReplaceAllString(demo, "")
}

func angleTo(shooterPos [3]float64, viewYaw, viewPitch float64, entityOrigin [3]float64) (angleDeg, depth, distUnits float64, ok bool) {
	ex, ey, ez := shooterPos[0], shooterPos[1], shooterPos[2]+eyeHeight
	tx, ty, tz := entityOrigin[0], entityOrigin[1], entityOrigin[2]+eyeHeight // head aim point
	dx, dy, dz := tx-ex, ty-ey, tz-ez
	dist := math.Sqrt(dx*dx + dy*dy + dz*dz)
	if dist < 1.0 {
		return 0, 0, 0, false
	}
	yaw := viewYaw * math.Pi / 180.0
	pitch := viewPitch * math.Pi / 180.0
	cp := math.Cos(pitch)
	fx := cp * math.Cos(yaw)
	fy := cp * math.Sin(yaw)
	fz := -math.Sin(pitch)
	depth = dx*fx + dy*fy + dz*fz
	if depth <= 1.0 {
		return 0, 0, 0, false
	}
	dot := depth / dist
	if dot > 1 {
		dot = 1
	} else if dot < -1 {
		dot = -1
	}
	return math.Acos(dot) * 180.0 / math.Pi, depth, dist, true
}

func isGun(e *common.Equipment) bool {
	if e == nil {
		return false
	}
	switch e.Type.Class() {
	case common.EqClassPistols, common.EqClassSMG, common.EqClassHeavy, common.EqClassRifle:
		return e.Type != common.EqZeus
	}
	return false
}

func main() {
	outPath := flag.String("out", "ranker_pro.jsonl", "output JSONL path")
	fovDeg := flag.Float64("fov", 15.0, "training aim cone radius in degrees")
	windowMs := flag.Float64("window-ms", 250.0, "hit label window after a snapshot")
	sampleStep := flag.Int("sample-step", 4, "sample every N game ticks")
	flag.Parse()
	demos := flag.Args()
	if len(demos) == 0 || *fovDeg <= 0 || *fovDeg > 60 || *sampleStep <= 0 {
		fmt.Fprintln(os.Stderr, "usage: pro_aim_extract [--out file.jsonl] [--fov 15] [--window-ms 250] [--sample-step 4] <demo.dem>...")
		os.Exit(2)
	}

	var allRows []pendingRow
	stats := struct {
		demos, sets, rows, positiveRows, posSets, multiSets, hurts int
	}{}
	sampleSeq := 0

	for di, path := range demos {
		demoName := strings.TrimSuffix(filepath.Base(path), filepath.Ext(path))
		demoMatch := matchKey(demoName)
		f, err := os.Open(path)
		if err != nil {
			fmt.Fprintf(os.Stderr, "open %s: %v\n", path, err)
			os.Exit(1)
		}
		parser := dem.NewParser(f)
		var hurts []HurtEvent
		var snapshots []snapshot
		var roundFallback int

		parser.RegisterEventHandler(func(e events.RoundStart) {
			roundFallback++
		})

		parser.RegisterEventHandler(func(e events.PlayerHurt) {
			if e.Attacker == nil || e.Player == nil || e.HealthDamage <= 0 {
				return
			}
			if e.Attacker.Entity == nil || e.Player.Entity == nil {
				return
			}
			hurts = append(hurts, HurtEvent{
				Tick:       parser.GameState().IngameTick(),
				AttackerID: e.Attacker.Entity.ID(),
				VictimID:   e.Player.Entity.ID(),
				Damage:     e.HealthDamage,
			})
		})

		parser.RegisterEventHandler(func(e events.FrameDone) {
			gs := parser.GameState()
			tick := gs.IngameTick()
			if tick <= 0 || tick%*sampleStep != 0 || gs.IsFreezetimePeriod() || !gs.IsMatchStarted() {
				return
			}
			curRound := gs.TotalRoundsPlayed()
			if curRound <= 0 {
				curRound = roundFallback
			}
			if curRound <= 0 {
				curRound = 1
			}
			playing := gs.Participants().Playing()
			for _, shooter := range playing {
				if shooter == nil || shooter.Entity == nil || !shooter.IsAlive() || shooter.IsBlinded() {
					continue
				}
				weapon := shooter.ActiveWeapon()
				if !isGun(weapon) {
					continue
				}
				sp := shooter.Position()
				yaw := float64(shooter.ViewDirectionX())
				pitch := float64(shooter.ViewDirectionY())

				var ids []int
				var feats [][aimFeatureN]float64
				for _, en := range playing {
					if en == nil || en == shooter || en.Entity == nil || !en.IsAlive() {
						continue
					}
					if en.Team == shooter.Team || !en.IsSpottedBy(shooter) {
						continue // hard visibility gate: only enemies the shooter actually spots
					}
					ep := en.Position()
					v := en.Velocity()
					ang, depth, dist, ok := angleTo([3]float64{sp.X, sp.Y, sp.Z}, yaw, pitch, [3]float64{ep.X, ep.Y, ep.Z})
					if !ok || depth <= 1 || ang > *fovDeg {
						continue
					}
					speed := math.Sqrt(v.X*v.X + v.Y*v.Y)
					ids = append(ids, en.Entity.ID())
					feats = append(feats, [aimFeatureN]float64{
						ang / *fovDeg,        // distNorm: angular offset / training cone
						depth,                // forward depth, units
						float64(en.Health()), // health
						dist * metersPerU,    // metres from the shooter
						0.0,                  // spottedAgeMs: candidate is spotted right now
						1.0,                  // bonesOk: demo uses the player's real head point
						speed,                // horizontal speed, units/s
						0.0,                  // candidates: filled below
					})
				}
				if len(ids) == 0 {
					continue
				}
				for i := range feats {
					feats[i][7] = float64(len(ids))
				}
				sampleSeq++
				snapshots = append(snapshots, snapshot{
					group:     di*10000 + curRound,
					sample:    sampleSeq,
					demo:      demoName,
					match:     demoMatch,
					round:     curRound,
					tick:      tick,
					shooter:   shooter.Name,
					weapon:    weapon.Type.String(),
					shooterID: shooter.Entity.ID(),
					candIDs:   ids,
					candFeat:  feats,
				})
			}
		})

		err = parser.ParseToEnd()
		_ = f.Close()
		if err != nil {
			fmt.Fprintf(os.Stderr, "%s: parse error: %v\n", demoName, err)
			os.Exit(1)
		}
		tickRate := parser.TickRate()
		if tickRate <= 0 {
			tickRate = 64.0
		}
		windowTicks := int(math.Ceil(*windowMs / 1000.0 * tickRate))

		// Index hurts by (attacker, victim) for fast forward-window lookups.
		type key struct{ a, v int }
		hurtMap := map[key][]int{}
		for _, h := range hurts {
			k := key{h.AttackerID, h.VictimID}
			hurtMap[k] = append(hurtMap[k], h.Tick)
		}
		for k := range hurtMap {
			sort.Ints(hurtMap[k])
		}
		posRows, posSets, multiSets := 0, 0, 0
		for i := range snapshots {
			s := &snapshots[i]
			if len(s.candIDs) > 1 {
				multiSets++
			}
			setPos := 0
			for ci, vid := range s.candIDs {
				label := 0
				ticks := hurtMap[key{s.shooterID, vid}]
				// Strictly after the snapshot tick: a hurt already processed in this tick
				// (or earlier) is not a future consequence of the target choice.
				lo := sort.SearchInts(ticks, s.tick+1)
				if lo < len(ticks) && ticks[lo] <= s.tick+windowTicks {
					label = 1
					posRows++
					setPos++
				}
				allRows = append(allRows, pendingRow{
					row: CandidateRow{
						Group:   s.group,
						Sample:  s.sample,
						Demo:    s.demo,
						Match:   s.match,
						Round:   s.round,
						Tick:    s.tick,
						Label:   label,
						Shooter: s.shooter,
						Weapon:  s.weapon,
						Feat:    s.candFeat[ci],
					},
					shooterID: s.shooterID,
					victimID:  vid,
				})
			}
			if setPos > 0 {
				posSets++
			}
		}
		demoRows := 0
		for i := range snapshots {
			demoRows += len(snapshots[i].candIDs)
		}
		stats.demos++
		stats.sets += len(snapshots)
		stats.rows += demoRows
		stats.positiveRows += posRows
		stats.posSets += posSets
		stats.multiSets += multiSets
		stats.hurts += len(hurts)
		fmt.Printf("%s: sets=%d multiCandidateSets=%d rows=%d posRows=%d posSets=%d hurts=%d tickrate=%.0f\n",
			demoName, len(snapshots), multiSets, demoRows, posRows, posSets, len(hurts), tickRate)
	}

	f, err := os.Create(*outPath)
	if err != nil {
		fmt.Fprintf(os.Stderr, "create %s: %v\n", *outPath, err)
		os.Exit(1)
	}
	w := bufio.NewWriterSize(f, 1<<20)
	enc := json.NewEncoder(w)
	for i := range allRows {
		if err := enc.Encode(&allRows[i].row); err != nil {
			fmt.Fprintf(os.Stderr, "write: %v\n", err)
			os.Exit(1)
		}
	}
	if err := w.Flush(); err != nil {
		fmt.Fprintf(os.Stderr, "flush: %v\n", err)
		os.Exit(1)
	}
	_ = f.Close()
	// Per-demo stats.rows was cumulative above; recompute the printed total correctly.
	totalRows := len(allRows)
	fmt.Printf("TOTAL demos=%d sets=%d multiCandidateSets=%d rows=%d positives=%d (%.2f%%) posSets=%d hurts=%d -> %s\n",
		stats.demos, stats.sets, stats.multiSets, totalRows, stats.positiveRows,
		100.0*float64(stats.positiveRows)/math.Max(1, float64(totalRows)),
		stats.posSets, stats.hurts, *outPath)
}
