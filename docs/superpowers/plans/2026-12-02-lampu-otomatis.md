# Lampu Otomatis (LDR + Relay) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lampu LED 12 V menyala otomatis saat ruangan gelap dan bisa diatur (Auto/ON/OFF) dari web, memakai jalur firmware ringkas yang sudah ada.

**Architecture:** Firmware ESP32 menambah LDR (GPIO34) + relay (GPIO25), menerima `lamp_mode`/`ldr_threshold` dari response `/api/ingest`, dan mengirim `lamp_on`/`ldr` dalam payload ringkas. Web menyimpan mode di `system_settings`, menampilkan kartu kontrol di Beranda, dan meneruskan status lampu di `/api/status` serta `/api/device/latest`.

**Tech Stack:** Next.js 15, React 19, TypeScript, libSQL/Turso, ESP32 Arduino (core 3.3.12), relay 5 V optocoupler, LDR.

**Spec:** `docs/superpowers/specs/2026-12-02-lampu-otomatis-design.md`

## Global Constraints

- LED 12 V 2835 4,8 W/m, 3 m = 14,4 W / 1,2 A; boost 12 V ≥3 A; fuse 3 A.
- Baterai 1S paralel (3,7 V); jangan ubah ke 3S.
- Relay 5 V optocoupler 10 A; `RELAY_PIN = GPIO25`; `LDR_PIN = GPIO34`; gelap = nilai ADC tinggi.
- Relay active-low/high belum pasti; firmware memakai `RELAY_ACTIVE_LOW` dan harus dites.
- Tanpa jadwal shalat/jam untuk lampu; tanpa dimming; tanpa payload lengkap.
- Perubahan setting hanya lewat admin PIN.
- Firmware ringkas tetap mengirim tiap 2 detik; kontrol lampu tidak boleh bergantung pada INA219.
- Tanpa NVS: setelah reboot kembali ke `auto`; relay OFF ±2 detik saat boot.
- Hysteresis LDR 150 ADC; threshold default 1800; range valid 100–4000.

## Review Focus

- Relay module active-low/high: salah polaritas membuat lampu menyala saat harus mati.
- LDR gelap/terang terbalik atau berosilasi: histeresis dan posisi sensor harus diuji.
- INA219 dicabut/rusak: kontrol lampu dan POST 2 detik harus tetap jalan dengan V/I = 0.
- Boot tanpa WiFi/server: relay OFF 2 detik lalu auto, bukan terus OFF.
- Satu lampu: indikator lama "Kecerahan lampu" dan "Prioritas lampu" tidak boleh menyesatkan.

---

### Task 1: Skema DB, tipe, dan settings API

**Files:**
- Modify: `src/lib/migrations.ts` (tambah migration version 3)
- Modify: `src/lib/types.ts` (`LampMode`, `Settings`, `StatusResponse`)
- Modify: `src/lib/settings.ts` (`SETTINGS_SQL`, `toSettings`, `parseSettingsPatch`)
- Test: `scripts/uji-lokal.mjs` (tambah blok pemeriksaan)

**Interfaces:**
- Produces: `type LampMode = "auto" | "on" | "off"`; `Settings.lamp_mode: LampMode`; `Settings.ldr_threshold: number`.
- Produces: `GET /api/settings` dan `PATCH /api/settings` menerima/mengembalikan kedua field.
- Produces: `StatusResponse.lamp_mode: LampMode`, `StatusResponse.lamp_on: number | null`, `StatusResponse.ldr: number | null`.

- [ ] **Step 1: Tulis pemeriksaan gagal di `scripts/uji-lokal.mjs`**

Tambahkan sebelum blok "10. Hapus sesi" (atau di akhir sebelum ringkasan):

```js
console.log("10. Lampu otomatis");
r = await call("GET", "/api/settings");
check("lamp_mode default auto", r.json?.lamp_mode === "auto", r.json);
check("ldr_threshold default 1800", r.json?.ldr_threshold === 1800, r.json);
r = await call("PATCH", "/api/settings", { body: { lamp_mode: "on" }, auth: true });
check("set lamp_mode on", r.status === 200 && r.json?.lamp_mode === "on", r.json);
r = await call("PATCH", "/api/settings", { body: { lamp_mode: "ngawur" }, auth: true });
check("lamp_mode invalid -> 400", r.status === 400, r.json);
r = await call("PATCH", "/api/settings", { body: { ldr_threshold: 5000 }, auth: true });
check("ldr_threshold invalid -> 400", r.status === 400, r.json);
```

- [ ] **Step 2: Jalankan test, pastikan gagal**

```powershell
Remove-Item data/local.db -ErrorAction SilentlyContinue
npm run build
npm run start -- -p 3100
# terminal lain:
npm run uji:lokal
```
Expected: `lamp_mode default auto` gagal (undefined).

- [ ] **Step 3: Tambah migration version 3 di `src/lib/migrations.ts`**

Tambahkan objek migration setelah version 2:

```ts
{
  version: 3,
  statements: () => [
    "ALTER TABLE system_settings ADD COLUMN lamp_mode TEXT NOT NULL DEFAULT 'auto'",
    "ALTER TABLE system_settings ADD COLUMN ldr_threshold INTEGER NOT NULL DEFAULT 1800",
    "ALTER TABLE device_readings ADD COLUMN lamp_on INTEGER",
    "ALTER TABLE device_readings ADD COLUMN ldr INTEGER",
  ],
},
```

- [ ] **Step 4: Update `src/lib/types.ts`**

```ts
export type LampMode = "auto" | "on" | "off";
```

Tambahkan ke `Settings`:
```ts
lamp_mode: LampMode;
ldr_threshold: number;
```

Tambahkan ke `StatusResponse`:
```ts
lamp_mode: LampMode;
lamp_on: number | null;
ldr: number | null;
```

- [ ] **Step 5: Update `src/lib/settings.ts`**

- `SETTINGS_SQL`: tambah `lamp_mode, ldr_threshold`.
- `toSettings`: `lamp_mode: str(r.lamp_mode) as LampMode` (fallback `"auto"` jika bukan salah satu), `ldr_threshold: num(r.ldr_threshold)`.
- `parseSettingsPatch`:
  ```ts
  if (body.lamp_mode !== undefined) {
    if (body.lamp_mode !== "auto" && body.lamp_mode !== "on" && body.lamp_mode !== "off") {
      throw new ValidationError("lamp_mode harus 'auto', 'on', atau 'off'");
    }
    patch.lamp_mode = body.lamp_mode;
  }
  const threshold = optionalNumberField(body, "ldr_threshold", {
    min: 100, max: 4000, integer: true, label: "Ambang cahaya",
  });
  if (threshold !== undefined) patch.ldr_threshold = threshold;
  ```

- [ ] **Step 6: Jalankan tsc + test**

```powershell
npx tsc --noEmit
npm run build
# server ulang, lalu:
npm run uji:lokal
```
Expected: semua pemeriksaan lampu lulus.

- [ ] **Step 7: Commit**

```bash
git add src/lib/migrations.ts src/lib/types.ts src/lib/settings.ts scripts/uji-lokal.mjs
git commit -m "feat: tambah pengaturan lampu otomatis (lamp_mode, ldr_threshold)"
```

---

### Task 2: Payload ringkas `lamp_on`/`ldr`, response ingest, status, CSV

**Files:**
- Modify: `src/lib/deviceReadings.ts`
- Modify: `src/lib/status.ts`
- Modify: `src/lib/device.ts`
- Modify: `src/app/api/ingest/route.ts`
- Test: `scripts/uji-lokal.mjs`

**Interfaces:**
- Consumes: `Settings.lamp_mode`, `Settings.ldr_threshold` dari Task 1.
- Produces: `DeviceReading.lamp_on: number | null`, `DeviceReading.ldr: number | null`.
- Produces: `DeviceReadingInput.lamp_on: number | null`, `DeviceReadingInput.ldr: number | null`.
- Produces: response compact `{ ok, id, lamp_mode, ldr_threshold }`.
- Produces: `buildDeviceConfig` mengembalikan `lamp_mode`, `ldr_threshold`.
- Produces: CSV header `...;rssi_dBm;lampu;ldr`.

- [ ] **Step 1: Tulis pemeriksaan gagal di `scripts/uji-lokal.mjs`**

Tambahkan setelah blok lampu Task 1:

```js
r = await call("POST", "/api/ingest", {
  body: { device_id: "ms-01", gen_voltage: 3.8, gen_current: 0.012, rssi: -50, lamp_on: 1, ldr: 2100 },
  key: KEY,
});
check("ingest ringkas + lamp_on/ldr", r.status === 200, r);
check("response berisi lamp_mode", r.json?.lamp_mode === "on", r.json);
check("response berisi ldr_threshold", r.json?.ldr_threshold === 1800, r.json);
r = await call("GET", "/api/device/latest");
check("latest punya lamp_on/ldr", r.json?.reading?.lamp_on === 1 && r.json?.reading?.ldr === 2100, r.json);
r = await call("GET", "/api/status");
check("status punya lamp_mode", r.json?.lamp_mode === "on", r.json);
// Catatan: lamp_on/ldr di /api/status hanya terlihat saat tabel `readings` kosong
// (mode ringkas). `uji-lokal.mjs` sudah mengisi `readings` penuh, jadi uji
// lamp_on/ldr status secara manual dengan DB baru + hanya ingest ringkas.
r = await call("POST", "/api/ingest", {
  body: { device_id: "ms-01", gen_voltage: 3.8, gen_current: 0, rssi: -50, lamp_on: 0, ldr: 5000 },
  key: KEY,
});
check("ldr 5000 -> 400", r.status === 400, r.json);
const csv = await call("GET", "/api/device/export?minutes=60");
check("CSV punya kolom lampu;ldr", csv.text.includes("lampu;ldr"), csv.text.slice(0, 200));
```

- [ ] **Step 2: Jalankan test, pastikan gagal**

Server dengan DB baru; `npm run uji:lokal`.
Expected: `latest punya lamp_on/ldr` gagal.

- [ ] **Step 3: Update `src/lib/deviceReadings.ts`**

- `DeviceReadingInput` tambah `lamp_on: number | null`, `ldr: number | null`.
- `parseDeviceReading`:
  ```ts
  const lampOn = optionalBooleanField(body, "lamp_on");
  const ldr = optionalNumberField(body, "ldr", { min: 0, max: 4095, integer: true });
  return {
    ...,
    lamp_on: lampOn === undefined ? null : lampOn ? 1 : 0,
    ldr: ldr ?? null,
  };
  ```
  Import `optionalBooleanField`.
- `insertDeviceReading` SQL: tambah `lamp_on, ldr` dan args.
- `COLS`: tambah `lamp_on, ldr`.
- `toDeviceReading`: `lamp_on: numOrNull(r.lamp_on)`, `ldr: numOrNull(r.ldr)`.
- CSV header: `waktu;tegangan_baterai_V;arus_baterai_mA;daya_baterai_mW;rssi_dBm;lampu;ldr`; baris: `r.lamp_on === null ? "" : String(r.lamp_on)`, `r.ldr === null ? "" : String(r.ldr)`.

- [ ] **Step 4: Update `src/lib/types.ts` `DeviceReading`**

```ts
lamp_on: number | null;
ldr: number | null;
```

- [ ] **Step 5: Update `src/lib/device.ts` `buildDeviceConfig`**

Tambah:
```ts
lamp_mode: settings.lamp_mode,
ldr_threshold: settings.ldr_threshold,
```

- [ ] **Step 6: Update `src/lib/status.ts`**

- Saat fallback `device`:
  ```ts
  let lampOn: number | null = null;
  let ldr: number | null = null;
  if (reading) {
    lampOn = reading.lamp1_pct > 0 || reading.lamp2_pct > 0 ? 1 : 0;
  } else if (device) {
    reading = readingFromDevice(device, settings.mode);
    lampOn = device.lamp_on;
    ldr = device.ldr;
  }
  ```
- Return: `lamp_mode: settings.lamp_mode`, `lamp_on: lampOn`, `ldr`.
- `readingFromDevice` tidak perlu diubah selain tipe argumen (boleh tetap).

- [ ] **Step 7: Update `src/app/api/ingest/route.ts` compact response**

Sebelum `return` pada jalur ringkas:
```ts
const settings = await getSettings(db);
return NextResponse.json({
  ok: true,
  id,
  lamp_mode: settings.lamp_mode,
  ldr_threshold: settings.ldr_threshold,
});
```

- [ ] **Step 8: Jalankan tsc + test**

```powershell
npx tsc --noEmit
npm run build
# server ulang + npm run uji:lokal
```
Expected: semua lulus.

- [ ] **Step 9: Commit**

```bash
git add src/lib/deviceReadings.ts src/lib/device.ts src/lib/status.ts src/lib/types.ts src/app/api/ingest/route.ts scripts/uji-lokal.mjs
git commit -m "feat: payload lampu otomatis di device_readings + response ingest"
```

---

### Task 3: UI kontrol lampu + bersihkan indikator lama

**Files:**
- Create: `src/components/LampControlCard.tsx`
- Modify: `src/app/page.tsx`
- Modify: `src/app/uji-generator/page.tsx`

**Interfaces:**
- Consumes: `StatusResponse.lamp_mode`, `lamp_on`, `ldr`, `settings.ldr_threshold` dari Task 1/2.
- Produces: `<LampControlCard />` tanpa props; memakai `useStatusContext` + `useAdmin`.

- [ ] **Step 1: Buat `src/components/LampControlCard.tsx`**

Komponen client:
- Ambil `{ data, refresh }` dari `useStatusContext()`, `{ adminFetch }` dari `useAdmin()`.
- `mode = data?.lamp_mode ?? "auto"`, `threshold = data?.settings.ldr_threshold ?? 1800`, `ldr = data?.ldr ?? null`, `lampOn = data?.lamp_on ?? null`.
- State `thresholdDraft` (sync dari `threshold` via `useEffect`), `busy`, `error`.
- `saveMode(next)`:
  ```ts
  const res = await adminFetch("/api/settings", {
    method: "PATCH",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ lamp_mode: next }),
  });
  if (!res.ok) throw ...;
  refresh();
  ```
- `saveThreshold()` sama dengan `{ ldr_threshold: thresholdDraft }`.
- Tampilkan `Card` dengan judul "Kontrol Lampu", tiga tombol (`Auto (gelap)`, `Selalu ON`, `Selalu OFF`) dengan `aria-pressed`, status `StatusPill` (Lampu ON/OFF), teks "Cahaya: {ldr} ({Gelap/Terang})", slider `input type="range" min=100 max=4000`, tombol Simpan.
- Jika `data?.device?.online === false`, tampilkan catatan "Perangkat offline — mode diterapkan saat online".

- [ ] **Step 2: Pasang di Beranda**

Di `src/app/page.tsx`, import `LampControlCard`, lalu letakkan setelah grid kartu status (sebelum "Tren baterai 24 jam").

- [ ] **Step 3: Bersihkan indikator lama di Beranda**

- Pada baris "Kecerahan lampu", jika `compact`:
  - label menjadi **"Lampu"**;
  - nilai menjadi `data?.lamp_on === null ? "—" : data.lamp_on ? "ON" : "OFF"`;
  - bar tetap memakai `lampPct` (0) atau sembunyikan bar di mode ringkas.
- Pada kartu "Waktu shalat berikutnya", hapus `StatusPill` **"Prioritas lampu ..."** (jadwal tidak lagi mengontrol lampu). Hapus import `PRIORITY_LABELS` jika sudah tidak dipakai.

- [ ] **Step 4: Badge di Monitor Baterai**

Di `src/app/uji-generator/page.tsx`:
- Import `useStatusContext`; `const { data } = useStatusContext();`.
- Di footer kartu tegangan, tambahkan `StatusPill`:
  ```tsx
  {reading.lamp_on !== null && (
    <StatusPill tone={reading.lamp_on ? "success" : "neutral"}>
      Lampu {reading.lamp_on ? "ON" : "OFF"} · {data?.lamp_mode === "auto" ? "Auto" : data?.lamp_mode === "on" ? "ON" : "OFF"}
    </StatusPill>
  )}
  ```

- [ ] **Step 5: Verifikasi**

```powershell
npx tsc --noEmit
npm run build
npm run dev
```
Cek manual: login PIN, ubah mode, slider threshold, status berubah; Beranda tidak lagi menampilkan "Prioritas lampu".

- [ ] **Step 6: Commit**

```bash
git add src/components/LampControlCard.tsx src/app/page.tsx src/app/uji-generator/page.tsx
git commit -m "feat: kartu kontrol lampu otomatis di web"
```

---

### Task 4: Firmware ringkas — LDR, relay, parsing config

**Files:**
- Modify: `firmware/esp32_tegangan_generator/esp32_tegangan_generator.ino`
- Test: `arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32_tegangan_generator`

**Interfaces:**
- Consumes: response ingest `{ lamp_mode, ldr_threshold }` dari Task 2.
- Produces: payload `{ ..., lamp_on: 0|1, ldr: 0..4095 }`.

- [ ] **Step 1: Tambah konstanta dan state**

```cpp
const int RELAY_PIN = 25;
const int LDR_PIN = 34;
const bool RELAY_ACTIVE_LOW = false; // ubah setelah tes
const int LDR_HYSTERESIS = 150;
const int LDR_THRESHOLD_DEFAULT = 1800;
String lampMode = "auto";
int ldrThreshold = LDR_THRESHOLD_DEFAULT;
bool lampOn = false;
unsigned long bootMs = 0;
```

- [ ] **Step 2: Tambah fungsi relay & LDR**

```cpp
void setRelay(bool on) {
  digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}
int readLdr() {
  long sum = 0;
  for (int i = 0; i < 5; i++) sum += analogRead(LDR_PIN);
  return sum / 5;
}
void applyLamp() {
  if (millis() - bootMs < 2000) { setRelay(false); lampOn = false; return; }
  if (lampMode == "on") lampOn = true;
  else if (lampMode == "off") lampOn = false;
  else {
    int ldr = readLdr();
    if (ldr >= ldrThreshold + LDR_HYSTERESIS) lampOn = true;
    else if (ldr <= ldrThreshold - LDR_HYSTERESIS) lampOn = false;
  }
  setRelay(lampOn);
}
void parseConfig(const String &resp) {
  int m = resp.indexOf("\"lamp_mode\":\"");
  if (m >= 0) {
    int s = m + 13;
    int e = resp.indexOf('"', s);
    if (e > s) lampMode = resp.substring(s, e);
  }
  int t = resp.indexOf("\"ldr_threshold\":");
  if (t >= 0) {
    int v = resp.substring(t + 16).toInt();
    if (v >= 100 && v <= 4000) ldrThreshold = v;
  }
}
```

- [ ] **Step 3: Setup**

```cpp
pinMode(RELAY_PIN, OUTPUT);
setRelay(false);
pinMode(LDR_PIN, INPUT);
analogReadResolution(12);
bootMs = millis();
```

- [ ] **Step 4: Restrukturisasi loop**

- Setiap 500 ms: `applyLamp()` (baca LDR, atur relay).
- Setiap 200 ms: baca INA jika `inaSiap`; jika tidak, lewati (jangan `return`).
- Setiap 2 detik:
  - jika `inaSiap && jumlahSampel > 0` → rata-rata; jika tidak → `rataV = 0`, `rataA = 0`.
  - kirim payload dengan tambahan `lamp_on` dan `ldr`:
    ```cpp
    int ldrNow = readLdr();
    snprintf(body, sizeof(body),
      "{\"device_id\":\"%s\",\"gen_voltage\":%.3f,\"gen_current\":%.4f,\"rssi\":%d,\"lamp_on\":%d,\"ldr\":%d}",
      DEVICE_ID, rataV, rataA, (int)WiFi.RSSI(), lampOn ? 1 : 0, ldrNow);
    ```
  - `String resp = http.getString(); parseConfig(resp);` untuk response 2xx.
  - reset akumulator.
- Hapus `return` pada `if (!inaSiap)` di blok kirim; cukup lewati pembacaan INA.

- [ ] **Step 5: Compile**

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32_tegangan_generator
```
Expected: sukses.

- [ ] **Step 6: Uji hardware**

- Upload; Serial Monitor 115200.
- Web: mode ON → relay ON; OFF → OFF.
- Tutup/buka LDR → lampu ON/OFF; tidak kedip.
- Cabut INA219 → kontrol lampu tetap jalan; payload V/I=0.
- Reboot tanpa WiFi → relay OFF 2 detik, lalu auto.
- Sesuaikan `RELAY_ACTIVE_LOW` jika perlu.

- [ ] **Step 7: Commit**

```bash
git add firmware/esp32_tegangan_generator/esp32_tegangan_generator.ino
git commit -m "feat: kontrol lampu LDR + relay di firmware ringkas"
```

---

### Task 5: Dokumentasi + verifikasi penuh

**Files:**
- Modify: `docs/UJI_GENERATOR.md` (tambah bagian kontrol lampu)
- Modify: `docs/superpowers/specs/2026-12-02-lampu-otomatis-design.md` (catat hasil tes relay/threshold)
- Test: semua perintah di bawah

- [ ] **Step 1: Update dokumentasi**

Di `docs/UJI_GENERATOR.md`, tambah bagian:
- Mode Auto/ON/OFF, LDR GPIO34, relay GPIO25.
- Kalibrasi threshold.
- Catatan relay active-low/high.

- [ ] **Step 2: Verifikasi penuh**

```powershell
npx tsc --noEmit
npm run build
# DB baru + server 3100 + npm run uji:lokal
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32_tegangan_generator
```

- [ ] **Step 3: Commit**

```bash
git add docs/UJI_GENERATOR.md docs/superpowers/specs/2026-12-02-lampu-otomatis-design.md
git commit -m "docs: panduan kontrol lampu otomatis"
```
