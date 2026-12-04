# Desain: Kontrol Lampu Otomatis (LDR + Relay) — MEUNASAH-SIAGA

Tanggal: 2026-12-02
Status: diimplementasikan; validasi hardware (relay/LDR/INA219) pending

## 1. Intent (kenapa)
Dosen meminta lampu LED 12 V menyala otomatis saat ruangan gelap, dan bisa dinyalakan/dimatikan dari web. Jadwal shalat tidak lagi dipakai untuk kontrol lampu. Alat sekarang memakai firmware ringkas (memantau turbin), sehingga kontrol lampu belum ada.

## 2. Goals
- Lampu menyala saat ruangan gelap dan mati saat terang (LDR + histeresis).
- Web punya kontrol **Auto / Selalu ON / Selalu OFF** (admin PIN).
- Status lampu dan nilai LDR tampil di web.
- Tetap memakai jalur firmware ringkas + halaman Monitor Turbin.
- Perubahan mode dari web berlaku dalam ±2 detik (lewat response `/api/ingest`).
- Tidak mengubah alur data turbin yang sudah ada.

## 3. Non-goals
- Dimming/PWM (relay hanya on/off).
- Jadwal jam atau jadwal shalat untuk lampu.
- Pindah ke `esp32_contoh` (payload lengkap) atau membuat Beranda penuh.
- Mengubah konfigurasi baterai 1S paralel menjadi 3S.
- Kontrol lampu lewat internet tanpa ESP32 (relay tetap di alat).
- Menyimpan mode terakhir di NVS; setelah reboot alat kembali ke mode `auto` (lihat §10).

## 4. Constraints (hardware & sistem)
- LED: **Surya SLS 50N DC, 5 m, 12 V, 60 LED/m, ≤12 W/m, biru**. 5 m = 60 W / 5 A;
  3 m = 36 W / 3 A; 1,5 m = 18 W / 1,5 A. Untuk 1S: potong **1–1,5 m**; 3 m/5 m butuh
  3S atau PSU 12 V. Warna biru untuk dekorasi; lampu darurat sebaiknya putih/CW/WW.
- Baterai: **1S paralel** (3,7 V) + **boost 12 V** (output ≥3 A, input kuat).
- Relay: **5 V 1-channel, optocoupler, kontak 10 A**; coil dari 5 V modul powerbank.
- Fuse 3 A di jalur 12 V.
- **INA219 (0,1 Ω, 2 A) mengukur arus turbin**; jika arus turbin >2 A bisa saturasi. LED 12 V
  ditarik dari baterai/boost, **tidak lewat INA219**; tetap tambah fuse/BMS di sisi baterai.
- ESP32 DevKit; I2C INA219 tetap SDA21/SCL22.
- **Relay IN → GPIO25**; **LDR → GPIO34** (ADC1, input-only).
- LDR memakai **modul LM393**: **VCC 3,3 V, GND, AO → GPIO34, DO → GPIO27 (opsional)**.
  Jangan beri 5 V. Modul ini **AO/DO tinggi saat terang, rendah saat gelap**; firmware memakai
  `LDR_DARK_LOW = true`. Default `LDR_USE_DO = false`: kontrol lampu memakai AO + slider web.
  `LDR_USE_DO = true` memakai DO + potensiometer (slider web tidak dipakai).
- Relay active-low/high belum diketahui; firmware punya konstanta `RELAY_ACTIVE_LOW`.
- Firmware ringkas mengirim tiap 2 detik dan menerima response JSON.

## 5. Approaches yang dipertimbangkan
1. **Relay + LDR + mode di settings, firmware ringkas (dipilih).**
   - Paling kecil, cocok dengan hardware yang ada, on/off saja.
   - Tidak perlu payload lengkap.
2. **MOSFET module + PWM.**
   - Bisa dimming, tapi dosen hanya minta on/off; user memilih relay.
3. **`esp32_contoh` (payload lengkap).**
   - Membuat Beranda penuh, tapi butuh sensor PLN/ADC dan perubahan besar; ditunda.
4. **Jadwal jam di web/ESP32 (NTP/cron).**
   - Tidak dipakai; kebutuhan diganti sensor gelap.

## 6. Data model & migrasi
Migrasi baru **version 3**:

```sql
ALTER TABLE system_settings ADD COLUMN lamp_mode TEXT NOT NULL DEFAULT 'auto';
ALTER TABLE system_settings ADD COLUMN ldr_threshold INTEGER NOT NULL DEFAULT 1800;
ALTER TABLE device_readings ADD COLUMN lamp_on INTEGER;
ALTER TABLE device_readings ADD COLUMN ldr INTEGER;
```

- `lamp_mode`: `auto` | `on` | `off` (validasi di API).
- `ldr_threshold`: 100–4000 (ADC 12-bit).
- `lamp_on`: 0/1, nullable untuk data lama.
- `ldr`: 0–4095, nullable.
- Data lama tetap valid.

## 7. API
- `GET/PATCH /api/settings` (admin untuk PATCH):
  - Tambah `lamp_mode`, `ldr_threshold` di `SETTINGS_SQL`, `toSettings`, `parseSettingsPatch`.
- `POST /api/ingest` (payload ringkas):
  - Response menjadi `{ ok, id, lamp_mode, ldr_threshold }` agar ESP32 menerapkan mode.
  - `parseDeviceReading` menerima opsional `lamp_on` (0/1/bool) dan `ldr` (0–4095).
  - Insert ke `device_readings`.
  - Jalur payload lengkap: `buildDeviceConfig` juga menambah `lamp_mode`, `ldr_threshold` (untuk masa depan).
- `GET /api/device/latest` dan `/api/device/readings`: mengembalikan `lamp_on` dan `ldr`.
- `GET /api/status`: mengembalikan `lamp_mode`, `lamp_on`, `ldr`.
  - `lamp_mode` dari settings.
  - `lamp_on`: dari reading fallback (`device_readings`) atau `lamp1_pct > 0 || lamp2_pct > 0` untuk payload lengkap.
  - `ldr`: dari reading fallback; null untuk payload lengkap.
- CSV `/api/device/export`: tambah kolom `lampu;ldr` di akhir.

## 8. Tipe
- `LampMode = "auto" | "on" | "off"`.
- `Settings`: `lamp_mode`, `ldr_threshold`.
- `DeviceReading`: `lamp_on: number | null`, `ldr: number | null`.
- `StatusResponse`: `lamp_mode`, `lamp_on: number | null`, `ldr: number | null`.
- `DeviceReadingInput` dan `readingFromDevice` ikut menyesuaikan.

## 9. UI
### Beranda — kartu "Kontrol Lampu"
- Tiga tombol: **Auto (gelap)**, **Selalu ON**, **Selalu OFF**.
- Status: **Lampu: ON/OFF/Tidak diketahui**, **Mode: Auto/ON/OFF**, **Cahaya: 1234 (Gelap/Terang)**.
- **Slider "Ambang cahaya"** (250–3900) + tombol Simpan, supaya bisa dikalibrasi saat uji lapangan. Nilai LDR live ditampilkan. Admin PIN.
- Admin PIN (pakai `adminFetch`; jika 401, PIN dialog muncul).
- Setelah PATCH sukses, panggil `refresh()` dari `useStatusContext`.
- Jika perangkat offline: tampilkan catatan "Perangkat offline — mode diterapkan saat online".

### Beranda — bersihkan indikator lama
- Karena jadwal shalat tidak lagi mengontrol lampu, di mode ringkas ganti baris **"Kecerahan lampu"** dengan **status lampu baru** (ON/OFF/Auto).
- Badge **"Prioritas lampu"** pada kartu "Waktu shalat berikutnya" dihapus/diubah menjadi label jadwal shalat saja, agar tidak menyesatkan.
- Asumsi: LED 12 V baru adalah **satu-satunya lampu** yang dikontrol (bukan dua zona `lamp1`/`lamp2`). `lamp1_pct`/`lamp2_pct` tetap dipakai hanya untuk payload lengkap.

### Monitor Turbin
- Tambah badge kecil di kartu tegangan: **Lampu ON/OFF · Auto/ON/OFF**.
- Tidak perlu kartu kontrol penuh di sini (cukup Beranda), agar layout tidak penuh.

### Komponen
- `src/components/LampControlCard.tsx` (client, reusable).
- Gunakan `useStatusContext` untuk data dan `useAdmin` untuk PATCH.
- Gaya mengikuti `Card`, `StatusPill`, `BUTTON`.

## 10. Firmware (esp32_tegangan_generator, jalur ringkas)
### Pin & konstanta
```cpp
const int RELAY_PIN = 25;
const int LDR_PIN = 34;
const bool RELAY_ACTIVE_LOW = false;   // sesuaikan setelah tes
const int LDR_HYSTERESIS = 150;
const int LDR_THRESHOLD_DEFAULT = 1800;
```

### Setup
- `pinMode(RELAY_PIN, OUTPUT); setRelay(false);` di awal `setup()` (sebelum Serial/delay).
- `analogReadResolution(12); pinMode(LDR_PIN, INPUT);`
- `lampMode = "auto"; ldrThreshold = LDR_THRESHOLD_DEFAULT;`
- **WiFi non-blocking**: `WiFi.begin()` tanpa loop tunggu 15 detik; `loop()` segera jalan dan mencetak status saat tersambung.
- **Boot tanpa WiFi/server:** relay OFF selama ±2 detik, lalu masuk `auto` dengan `LDR_THRESHOLD_DEFAULT`. Tidak ada NVS; mode terakhir tidak disimpan setelah reboot.

### Loop
- Baca LDR tiap ±500 ms (boleh rata-rata 5 sampel). DO (GPIO27) juga dibaca;
  jika `LDR_USE_DO = true`, lampu mengikuti DO/potensiometer; AO tetap dikirim untuk tampilan.
- Tentukan `lampOn`:
  - `on` → true; `off` → false.
  - `auto` → histeresis dengan clamp: `onAt = min(threshold + HYST, 4095)`, `offAt = max(threshold - HYST, 0)`; jika `ldr >= onAt` → ON; jika `ldr <= offAt` → OFF; selain itu tahan.
- `setRelay(lampOn)`.
- INA219: **filter median-3** + batas absolut (V 0–30; I −5..5). Spike tunggal dibuang;
  perubahan beban yang bertahan (lampu ON) lolos setelah 2 sampel, jadi tidak terkunci di 0.
- Kirim payload ringkas + `lamp_on` (0/1) + `ldr`.
- Setelah POST sukses, baca response `lamp_mode` dan `ldr_threshold` (parse string sederhana; tidak perlu library baru).
- Serial print: mode, LDR, lampu.

### Perilaku saat offline
- Selama alat masih hidup, **mode terakhir tetap dipakai**; mode `auto` tetap berjalan lokal.
- Setelah reboot, kembali ke `auto` (lihat Setup). Tidak ada NVS.
- **Kontrol lampu tidak bergantung pada INA219.** Jika INA219 gagal/tidak terdeteksi:
  - tetap baca LDR dan kontrol relay;
  - tetap kirim payload tiap 2 detik dengan `gen_voltage = 0`, `gen_current = 0`, `lamp_on`, `ldr`;
  - tetap parsing response untuk `lamp_mode`/`ldr_threshold`;
  - jangan `return` dari `loop()` saat INA219 gagal (restrukturisasi blok kirim).

### Payload baru
```json
{"device_id":"ms-01","gen_voltage":3.84,"gen_current":0.0144,"rssi":-35,"lamp_on":1,"ldr":2100}
```

## 11. Testing
- `npx tsc --noEmit`, `npm run build`.
- Firmware compile di Arduino IDE (ESP32 Dev Module, COM13).
- Hardware:
  - Mode ON/OFF dari web → relay klik/nyala sesuai.
  - Tutup/buka LDR → lampu ON/OFF; cek histeresis tidak kedip.
  - Kalibrasi `ldr_threshold` lewat slider web (gelap/terang).
  - Lepas WiFi → mode terakhir/auto tetap jalan.
  - **Boot tanpa WiFi/server** → relay OFF ±2 detik, lalu auto dengan threshold default.
  - **Cabut INA219** → kontrol lampu tetap jalan; payload tetap terkirim dengan V/I = 0.
  - **Beban turbin berubah**: filter median harus menerima perubahan arus turbin (0 → arus → 0).
  - **Threshold 250/3900**: auto tetap bisa ON/OFF di ujung rentang.
  - Cek relay active-low/high; sesuaikan konstanta.
- Web:
  - Admin PIN; tombol mode; slider ambang; status berubah.
  - Perangkat offline → catatan.
  - Status lampu memakai data kompak walau `readings` berisi data lama.
  - Ingest ringkas memperbarui `device_status` (device online).
  - CSV berisi `lampu;ldr`.
- Lapangan:
  - LED 3 m + boost 12 V + relay + fuse 3 A; ukur arus; cek runtime baterai.

## 12. Open items (perlu tes hardware)
- Relay module **active-low atau active-high**: tes; set `RELAY_ACTIVE_LOW` sesuai hasil.
- Kalibrasi **threshold LDR** (250–3900) dan verifikasi nilai AO modul LM393 gelap/terang
  di Serial Monitor: **VCC 3,3 V, GND, AO → GPIO34** (gelap = rendah).
- Model/boost 12 V: pastikan output ≥3 A; ukur arus LED sebenarnya.
- **INA219 bisa saturasi** jika arus turbin >2 A; ukur arus turbin dengan multimeter. LED 12 V
  berada di sisi baterai/boost, tidak lewat INA219; tambah fuse/BMS sisi baterai.
- Kartu kontrol ditempatkan di **Beranda**; badge status di **Monitor Turbin**. (Diputuskan.)
- LED 12 V baru menggantikan **satu lampu** yang sama (`lamp1`/`lamp2` legacy tidak dipakai di mode ringkas).

## 13. Yang diserahkan ke builder
- Implementasi migrasi, API, tipe, UI, firmware sesuai di atas.
- Penempatan komponen UI dan detail gaya mengikuti pola yang ada.
- Penanganan error/PIN mengikuti `adminFetch`.
- Tidak menambah fitur di luar scope (dimming, jadwal, payload lengkap).
