// Silenzio — CS2/Tools/cs2_synth.mjs : offline synthetic recoil dataset generator.
//
// Recreates the CS2 weapon recoil table + punch dynamics (same formulas and constants as
// game files) and writes JSONL in the exact format Silenzio::Nn::Recorder produces, so
// CS2/Tools/nn_train.cpp can train without recording live sprays.
//
// Model + weapon params derived from https://github.com/akiver/cs-spray-patterns (MIT),
// which matches CS2 demos to ~1e-6 degrees. No dependencies; Node 18+ (ESM).
//
// Usage:
//   node CS2/Tools/cs2_synth.mjs --out nn_data/recoil_synth.jsonl [--sprays 1] [--noVelEvery 0]
//   build/nn_train nn_data/recoil_synth.jsonl --out CS2/Include/Silenzio/Nn/NnWeightsRecoil.h
//
// Features written per frame while shots > 0:
//   spray, shots, dt, sens, fov, weapon (item defindex), px, py (punch degrees),
//   vx, vy (punch velocity deg/s), velOk (1 unless --noVelEvery marks fallback rows),
//   mx, my (previous mouse counts), dpx, dpy (label = punch[t+1] - punch[t]).

import fs from 'node:fs';
import path from 'node:path';

// ---- weapon params (CS2 game files, via cs-spray-patterns) ---------------------------
const PARAMS = {
    weapon_g3sg1: { seed: 29908, angle: 0, angleVar: 30, mag: 30, magVar: 4, cycleTime: 0.25, clipSize: 20, isFullAuto: true, hasDetachableSilencer: false },
    weapon_galilar: { seed: 51191, angle: 0, angleVar: 70, mag: 21, magVar: 1, cycleTime: 0.09, clipSize: 35, isFullAuto: true, hasDetachableSilencer: false },
    weapon_m249: { seed: 50310, angle: 0, angleVar: 50, mag: 25, magVar: 2, cycleTime: 0.08, clipSize: 100, isFullAuto: true, hasDetachableSilencer: false },
    weapon_famas: { seed: 39623, angle: 0, angleVar: [60, 50], mag: 20, magVar: 1, cycleTime: 0.09, clipSize: 25, isFullAuto: true, hasDetachableSilencer: false },
    weapon_m4a1: { seed: 38965, angle: 0, angleVar: 70, mag: 23, magVar: 0, cycleTime: 0.09, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_mac10: { seed: 34079, angle: 0, angleVar: 70, mag: 18, magVar: 1, cycleTime: 0.075, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_awp: { seed: 4100, angle: 0, angleVar: 20, mag: [78, 25], magVar: [15, 2], cycleTime: 1.455, clipSize: 5, isFullAuto: false, hasDetachableSilencer: false },
    weapon_p90: { seed: 6213, angle: 0, angleVar: 70, mag: 16, magVar: 1, cycleTime: 0.07, clipSize: 50, isFullAuto: true, hasDetachableSilencer: false },
    weapon_aug: { seed: 24204, angle: 0, angleVar: 60, mag: [24, 16], magVar: 0, cycleTime: 0.1, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_mp5sd: { seed: 61649, angle: 0, angleVar: 70, mag: 16, magVar: 1, cycleTime: 0.08, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_ak47: { seed: 223, angle: 0, angleVar: 70, mag: 30, magVar: 0, cycleTime: 0.1, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_xm1014: { seed: 24862, angle: 0, angleVar: 20, mag: 80, magVar: 20, cycleTime: 0.35, clipSize: 7, isFullAuto: true, hasDetachableSilencer: false },
    weapon_glock: { seed: 4484, angle: 0, angleVar: 20, mag: [18, 30], magVar: [0, 5], cycleTime: 0.15, clipSize: 20, isFullAuto: false, hasDetachableSilencer: false },
    weapon_bizon: { seed: 36387, angle: 0, angleVar: 70, mag: 18, magVar: 1, cycleTime: 0.08, clipSize: 64, isFullAuto: true, hasDetachableSilencer: false },
    weapon_mag7: { seed: 12518, angle: 0, angleVar: 20, mag: 165, magVar: 25, cycleTime: 0.85, clipSize: 5, isFullAuto: false, hasDetachableSilencer: false },
    weapon_negev: { seed: 57966, angle: 0, angleVar: 0, mag: 20, magVar: 2, cycleTime: 0.075, clipSize: 150, isFullAuto: true, hasDetachableSilencer: false },
    weapon_sawedoff: { seed: 1089, angle: 0, angleVar: 20, mag: 143, magVar: 22, cycleTime: 0.85, clipSize: 7, isFullAuto: false, hasDetachableSilencer: false },
    weapon_tec9: { seed: 789, angle: 0, angleVar: 60, mag: 23, magVar: 3, cycleTime: 0.12, clipSize: 18, isFullAuto: false, hasDetachableSilencer: false },
    weapon_hkp2000: { seed: 5426, angle: 0, angleVar: 0, mag: 26, magVar: 0, cycleTime: 0.17, clipSize: 13, isFullAuto: false, hasDetachableSilencer: false },
    weapon_mp7: { seed: 61649, angle: 0, angleVar: 70, mag: 16, magVar: 1, cycleTime: 0.08, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_mp9: { seed: 50729, angle: 0, angleVar: 70, mag: 21, magVar: 1, cycleTime: 0.07, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_nova: { seed: 7763, angle: 0, angleVar: 20, mag: 143, magVar: 22, cycleTime: 0.88, clipSize: 8, isFullAuto: false, hasDetachableSilencer: false },
    weapon_p250: { seed: 9788, angle: 0, angleVar: 10, mag: 26, magVar: 3, cycleTime: 0.15, clipSize: 13, isFullAuto: false, hasDetachableSilencer: false },
    weapon_scar20: { seed: 19364, angle: 0, angleVar: 30, mag: 31, magVar: 4, cycleTime: 0.25, clipSize: 20, isFullAuto: true, hasDetachableSilencer: false },
    weapon_sg556: { seed: 43500, angle: 0, angleVar: 60, mag: [28, 19], magVar: 2, cycleTime: 0.11, clipSize: 30, isFullAuto: true, hasDetachableSilencer: false },
    weapon_ssg08: { seed: 1278, angle: 0, angleVar: 20, mag: [33, 25], magVar: [15, 2], cycleTime: 1.25, clipSize: 10, isFullAuto: false, hasDetachableSilencer: false },
    weapon_fiveseven: { seed: 33244, angle: 0, angleVar: 5, mag: 25, magVar: 4, cycleTime: 0.15, clipSize: 20, isFullAuto: false, hasDetachableSilencer: false },
    weapon_elite: { seed: 24563, angle: 0, angleVar: 20, mag: 27, magVar: 4, cycleTime: 0.12, clipSize: 30, isFullAuto: false, hasDetachableSilencer: false },
    weapon_ump45: { seed: 59299, angle: 0, angleVar: 40, mag: 23, magVar: 1, cycleTime: 0.09, clipSize: 25, isFullAuto: true, hasDetachableSilencer: false },
    weapon_m4a1_silencer: { seed: 38965, angle: 0, angleVar: 65, mag: [25, 21], magVar: [3, 0], cycleTime: 0.1, clipSize: 20, isFullAuto: true, hasDetachableSilencer: true },
    weapon_usp_silencer: { seed: 5426, angle: 0, angleVar: 0, mag: [29, 23], magVar: 0, cycleTime: 0.17, clipSize: 12, isFullAuto: false, hasDetachableSilencer: true },
    weapon_cz75a: { seed: 9788, angle: 0, angleVar: [120, 180], mag: [31, 27], magVar: [6, 12], cycleTime: 0.1, clipSize: 12, isFullAuto: true, hasDetachableSilencer: false },
    weapon_revolver: { seed: 12345, angle: [0, 3], angleVar: [40, 50], mag: [20, 45], magVar: [0, 6], cycleTime: 0.5, clipSize: 8, isFullAuto: true, hasDetachableSilencer: false },
    weapon_deagle: { seed: 1454, angle: 0, angleVar: 60, mag: 48.200001, magVar: 18, cycleTime: 0.225, clipSize: 7, isFullAuto: false, hasDetachableSilencer: false },
};

// item definition index (items_game.txt), same ids ReadActiveWeaponDefIndex returns.
const WEAPON_INDEX = {
    weapon_deagle: 1, weapon_elite: 2, weapon_fiveseven: 3, weapon_glock: 4, weapon_ak47: 7,
    weapon_aug: 8, weapon_awp: 9, weapon_famas: 10, weapon_g3sg1: 11, weapon_galilar: 13,
    weapon_m249: 14, weapon_m4a1: 16, weapon_mac10: 17, weapon_p90: 19, weapon_mp5sd: 23,
    weapon_ump45: 24, weapon_xm1014: 25, weapon_bizon: 26, weapon_mag7: 27, weapon_negev: 28,
    weapon_sawedoff: 29, weapon_tec9: 30, weapon_hkp2000: 32, weapon_mp7: 33, weapon_mp9: 34,
    weapon_nova: 35, weapon_p250: 36, weapon_scar20: 38, weapon_sg556: 39, weapon_ssg08: 40,
    weapon_m4a1_silencer: 60, weapon_usp_silencer: 61, weapon_cz75a: 63, weapon_revolver: 64,
};

// ---- CS2 recoil model (port of cs-spray-patterns, MIT) -------------------------------
const PUNCH_DECAY_EXP = 8;
const PUNCH_DECAY_LIN = 18;
const VELOCITY_DECAY = 4.5;
const VELOCITY_CUTOFF = 1 / 32;
const PUNCH_LIMIT = 89;
const TICK_INTERVAL = 1 / 64;
const SAMPLE_INTERVAL = 1 / 128;
const SAMPLES_CACHED = 128;
const TABLE_ENTRIES = 64;
const f32 = Math.fround;

class UniformRandomStream {
    constructor(seed = 0) {
        this.idum = 0; this.iy = 0; this.iv = new Array(32).fill(0);
        this.setSeed(seed);
    }
    setSeed(seed) { this.idum = seed < 0 ? seed : -seed; this.iy = 0; }
    generate() {
        const IA = 16807, IM = 2147483647, IQ = 127773, IR = 2836, NDIV = 1 + Math.trunc((IM - 1) / 32);
        let j, k;
        if (this.idum <= 0 || this.iy === 0) {
            this.idum = -this.idum < 1 ? 1 : -this.idum;
            for (j = 32 + 7; j >= 0; j--) {
                k = Math.trunc(this.idum / IQ);
                this.idum = IA * (this.idum - k * IQ) - IR * k;
                if (this.idum < 0) this.idum += IM;
                if (j < 32) this.iv[j] = this.idum;
            }
            this.iy = this.iv[0];
        }
        k = Math.trunc(this.idum / IQ);
        this.idum = IA * (this.idum - k * IQ) - IR * k;
        if (this.idum < 0) this.idum += IM;
        j = Math.trunc(this.iy / NDIV);
        this.iy = this.iv[j];
        this.iv[j] = this.idum;
        return this.iy;
    }
    randomFloat(low = 0, high = 1) {
        const AM = 1 / 2147483647, RNMX = 1 - 1.2e-7;
        const lowF = f32(low), highF = f32(high);
        let value = f32(AM * this.generate());
        if (value > RNMX) value = f32(RNMX);
        return f32(f32(value * f32(highF - lowF)) + lowF);
    }
}

function valueForMode(v, mode) {
    return f32(Array.isArray(v) ? v[Math.min(mode, v.length - 1)] : v);
}

function generateRecoilTable(weapon, mode) {
    const random = new UniformRandomStream(weapon.seed);
    const angleBase = valueForMode(weapon.angle, mode);
    const angleVar = valueForMode(weapon.angleVar, mode);
    const magBase = valueForMode(weapon.mag, mode);
    const magVar = valueForMode(weapon.magVar, mode);
    const smooth = weapon.isFullAuto;
    const table = [];
    let angleAcc = 0, magAcc = 0;
    for (let i = 0; i < TABLE_ENTRIES; i++) {
        const angle = f32(angleBase + random.randomFloat(-angleVar, angleVar));
        const magnitude = f32(magBase + random.randomFloat(-magVar, magVar));
        if (smooth && i > 0) {
            angleAcc = f32(angleAcc + f32(f32(angle - angleAcc) * 0.55));
            magAcc = f32(magAcc + f32(f32(magnitude - magAcc) * 0.55));
        } else {
            angleAcc = angle; magAcc = magnitude;
        }
        if (smooth && i < 4) magAcc = f32(magAcc * f32(f32(f32(i * 0.25) * 0.25) + 0.75));
        table.push({ angle: angleAcc, magnitude: magAcc });
    }
    return table;
}

function velocityAfter(v, t) {
    const s = Math.exp(-VELOCITY_DECAY * Math.max(0, t));
    const x = v[0] * s, y = v[1] * s;
    return Math.hypot(x, y) < VELOCITY_CUTOFF ? [0, 0] : [x, y];
}

function decayPunch(p, expScale, linearAmount) {
    const pitch = p[0] * expScale, yaw = p[1] * expScale;
    const len = Math.hypot(pitch, yaw);
    if (len <= linearAmount) return [0, 0];
    const scale = 1 - linearAmount / len;
    return [pitch * scale, yaw * scale];
}

function punchAfter(punch, velocity, elapsed) {
    const position = Math.max(0, elapsed) / SAMPLE_INTERVAL;
    const index = Math.floor(position);
    const fraction = position - index;
    const expScale = Math.exp(-PUNCH_DECAY_EXP * SAMPLE_INTERVAL);
    const linearAmount = PUNCH_DECAY_LIN * SAMPLE_INTERVAL;
    const samples = [punch];
    for (let i = 1; i <= Math.min(index + 1, SAMPLES_CACHED); i++) {
        const d = decayPunch(samples[i - 1], expScale, linearAmount);
        const s0 = velocityAfter(velocity, (i - 1) * SAMPLE_INTERVAL);
        const s1 = velocityAfter(velocity, i * SAMPLE_INTERVAL);
        samples.push([d[0] + (s0[0] + s1[0]) * SAMPLE_INTERVAL * 0.5,
                      d[1] + (s0[1] + s1[1]) * SAMPLE_INTERVAL * 0.5]);
    }
    const sampleAt = (i) => {
        if (i < samples.length) return samples[i];
        const last = samples[samples.length - 1];
        const scale = expScale ** (i - samples.length + 1);
        return [last[0] * scale, last[1] * scale];
    };
    const a = sampleAt(index), b = sampleAt(index + 1);
    const at = (axis) => Math.max(-PUNCH_LIMIT, Math.min(PUNCH_LIMIT, a[axis] + (b[axis] - a[axis]) * fraction));
    const res = [at(0), at(1)];
    return Math.hypot(res[0], res[1]) < VELOCITY_CUTOFF ? [0, 0] : res;
}

function recoilImpulse(entry) {
    const rad = entry.angle * Math.PI / 180;
    return [-Math.cos(rad) * entry.magnitude, -Math.sin(rad) * entry.magnitude];
}

class Cs2Punch {
    constructor() { this.punch = [0, 0]; this.velocity = [0, 0]; this.baseTime = 0; }
    bulletPunch(time) { return punchAfter(this.punch, this.velocity, time - this.baseTime); }
    kick(time, entry) {
        const rebased = punchAfter(this.punch, this.velocity, time + TICK_INTERVAL - this.baseTime);
        const decayed = velocityAfter(this.velocity, time + TICK_INTERVAL / 2 - this.baseTime);
        const impulse = recoilImpulse(entry);
        this.punch = rebased;
        this.velocity = [decayed[0] + impulse[0], decayed[1] + impulse[1]];
        this.baseTime = time + TICK_INTERVAL / 2;
    }
}

// small deterministic PRNG for feature variation (not game data)
function mulberry32(a) {
    return () => {
        a |= 0; a = (a + 0x6D2B79F5) | 0;
        let t = Math.imul(a ^ (a >>> 15), 1 | a);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

// ---- CLI -----------------------------------------------------------------------------
const args = process.argv.slice(2);
function opt(name, def) {
    const i = args.indexOf(name);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : def;
}
const outPath = opt('--out', 'nn_data/recoil_synth.jsonl');
const spraysPerCombo = Math.max(1, parseInt(opt('--sprays', '2'), 10));
// Default 0: keep only velOk=1 rows (runtime uses NN only when velocity is available).\n// Use e.g. --noVelEvery 4 to mix in rows with velOk=0 as a fallback training signal.\nconst noVelEvery = Math.max(0, parseInt(opt('--noVelEvery', '0'), 10));
const dtList = opt('--dts', '0.015625,0.010416667,0.0078125,0.006944444,0.004166667')
    .split(',').map(Number).filter((v) => v > 0);
const phases = 4;

const featureRng = mulberry32(0x51A3C0DE);
const shotRng = new UniformRandomStream(1);
const lines = [];
let sprayId = 0;
let velSprays = 0, noVelSprays = 0;

for (const [name, w] of Object.entries(PARAMS)) {
    const weaponIdx = WEAPON_INDEX[name];
    if (!weaponIdx) continue;
    const mode = w.hasDetachableSilencer ? 1 : 0;
    const table = generateRecoilTable(w, mode);
    const byIndex = w.isFullAuto; // non-burst full-auto uses recoil index; others random entries

    for (const dt of dtList) {
        for (let sp = 0; sp < spraysPerCombo * phases; sp++) {
            const noVel = noVelEvery > 0 && (sprayId % noVelEvery === 0);
            if (noVel) ++noVelSprays; else ++velSprays;

            const phase = (sp % phases) * 0.25 * dt;
            const shotTimes = [];
            for (let k = 0; k < w.clipSize; k++) shotTimes.push(k * w.cycleTime + phase);
            const entries = shotTimes.map((_, k) => byIndex
                ? k % TABLE_ENTRIES
                : Math.min(table.length - 1, Math.floor(shotRng.randomFloat(0, table.length))));

            const sens = +(0.4 + featureRng() * 3.2).toFixed(4);
            const fov = +(0.85 + featureRng() * 0.3).toFixed(4);
            const mx = Math.round((featureRng() - 0.5) * 30);
            const my = Math.round((featureRng() - 0.5) * 30);

            const punch = new Cs2Punch();
            let nextShot = 0, shots = 0;
            const snap = (t) => {
                while (nextShot < shotTimes.length && shotTimes[nextShot] <= t + 1e-12) {
                    punch.kick(shotTimes[nextShot], table[entries[nextShot]]);
                    ++nextShot; ++shots;
                }
                const p = punch.bulletPunch(t);
                const v = noVel ? [0, 0] : velocityAfter(punch.velocity, t - punch.baseTime);
                return { shots, px: p[0], py: p[1], vx: v[0], vy: v[1] };
            };

            const endTime = shotTimes[shotTimes.length - 1] + 0.15;
            const frames = Math.ceil(endTime / dt);
            let prev = null;
            for (let f = 0; f <= frames; f++) {
                const cur = snap(f * dt);
                if (prev && prev.shots > 0) {
                    const dpx = cur.px - prev.px, dpy = cur.py - prev.py;
                    lines.push(`{"spray":${sprayId},"shots":${prev.shots},"dt":${dt.toFixed(8)},"sens":${sens},"fov":${fov},"weapon":${weaponIdx},"px":${prev.px.toFixed(6)},"py":${prev.py.toFixed(6)},"vx":${prev.vx.toFixed(6)},"vy":${prev.vy.toFixed(6)},"velOk":${noVel ? 0 : 1},"mx":${mx},"my":${my},"dpx":${dpx.toFixed(6)},"dpy":${dpy.toFixed(6)}}`);
                }
                prev = cur;
            }
            ++sprayId;
        }
    }
}

fs.mkdirSync(path.dirname(path.resolve(outPath)), { recursive: true });
fs.writeFileSync(outPath, lines.join('\n') + '\n');
console.log(`wrote ${lines.length} samples, ${sprayId} sprays (${velSprays} velOk=1, ${noVelSprays} velOk=0), dts=${dtList.join(',')}`);
