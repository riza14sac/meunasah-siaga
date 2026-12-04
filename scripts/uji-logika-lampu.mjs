// Regression test for the lamp/INA logic mirrored from the firmware.
// Run: node scripts/uji-logika-lampu.mjs
// It does not replace hardware testing; it pins the algorithm.

function median3(a) {
  const [x, y, z] = a;
  if ((x <= y && y <= z) || (z <= y && y <= x)) return y;
  if ((y <= x && x <= z) || (z <= x && x <= y)) return x;
  return z;
}

const V_MIN = 2.5, V_MAX = 4.3, I_MIN = -5, I_MAX = 5;

function filterSamples(samples) {
  const bufV = [0, 0, 0], bufI = [0, 0, 0];
  let init = false;
  const accepted = [];
  for (const s of samples) {
    if (!init) {
      for (let k = 0; k < 3; k++) { bufV[k] = s.v; bufI[k] = s.i; }
      init = true;
      continue;
    }
    bufV[0] = bufV[1]; bufV[1] = bufV[2]; bufV[2] = s.v;
    bufI[0] = bufI[1]; bufI[1] = bufI[2]; bufI[2] = s.i;
    const v = median3(bufV), i = median3(bufI);
    if (Number.isFinite(v) && Number.isFinite(i) && v >= V_MIN && v <= V_MAX && i >= I_MIN && i <= I_MAX) {
      accepted.push({ v, i });
    }
  }
  return accepted;
}

function ldrVoltage(rLdr) {
  // Modul LM393: LDR ke VCC, 10k ke GND, AO di tengah.
  return 3.3 * 10000 / (10000 + rLdr);
}

function clampThresholds(threshold, hysteresis = 150) {
  return {
    onAt: Math.min(threshold + hysteresis, 4095),
    offAt: Math.max(threshold - hysteresis, 0),
  };
}

let pass = 0, fail = 0;
function check(name, cond, detail) {
  if (cond) { pass++; console.log(`  ok   ${name}`); }
  else { fail++; console.log(`  FAIL ${name} :: ${JSON.stringify(detail)}`); }
}

const idle = Array.from({ length: 5 }, () => ({ v: 3.8, i: 0.012 }));
const lamp = Array.from({ length: 20 }, () => ({ v: 3.7, i: 4.5 }));
const back = Array.from({ length: 5 }, () => ({ v: 3.8, i: 0.012 }));
const accepted = filterSamples([...idle, { v: 8.352, i: 0 }, ...lamp, ...back]);
check("spike 8.352 V ditolak", !accepted.some((s) => s.v > 8), accepted);
check("beban lampu 4,5 A diterima", accepted.filter((s) => s.i > 4).length >= 18, accepted.filter((s) => s.i > 4).length);
check("kembali idle setelah lampu", accepted[accepted.length - 1].i < 0.1, accepted[accepted.length - 1]);

const dark = ldrVoltage(100000), light = ldrVoltage(1000);
check("modul LM393: gelap (100k) < terang (1k)", dark < light, { dark, light });
check("gelap di bawah ambang 1800", (dark / 3.3) * 4095 < 1800, dark);
check("terang di atas ambang 1800", (light / 3.3) * 4095 >= 1800, light);

const high = clampThresholds(3900), low = clampThresholds(250);
check("clamp atas: onAt <= 4095", high.onAt <= 4095, high);
check("clamp bawah: offAt >= 0", low.offAt >= 0, low);

console.log(`${pass} lulus, ${fail} gagal`);
process.exit(fail ? 1 : 0);
