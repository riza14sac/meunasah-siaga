# Monitor Turbin: tegangan & arus turbin tampil langsung di web

Panduan ini untuk menjalankan dashboard di laptop Windows, menerima data dari ESP32 + INA219,
dan membuka halaman **Monitor Turbin** dari HP atau dari internet.

> Pada rakitan ini INA219 dipasang di **keluaran turbin** (sebelum modul cas), sehingga
> `gen_voltage` dan `gen_current` berisi tegangan/arus turbin. Nama field JSON tetap `gen_*`
> agar firmware dan API tidak perlu diubah.

ESP32 mengirim data tiap 2 detik ke `POST /api/ingest`:

```json
{"device_id":"ms-01","gen_voltage":5.123,"gen_current":0.0123,"rssi":-61}
```

`gen_voltage` dalam volt (0–30), `gen_current` dalam ampere (−5 sampai 5, boleh tidak dikirim,
dianggap 0), `rssi` dalam dBm (boleh tidak dikirim). `lamp_on` (0/1) dan `ldr` (0–4095) opsional,
dipakai untuk status kontrol lampu. Header `x-api-key` wajib berisi kunci API.

Sketch untuk Arduino IDE: `firmware/esp32_tegangan_generator/esp32_tegangan_generator.ino`
(library "Adafruit INA219"). Isi `WIFI_SSID`, `WIFI_PASS`, `SERVER_URL` (IP laptop dari langkah 3),
dan `API_KEY` (sama dengan `DEVICE_API_KEY`), lalu upload.

## 1. Isi `.env.local`

Di folder proyek, salin `.env.example` menjadi `.env.local`, lalu isi kunci API. Kunci ini harus
sama persis dengan yang ditulis di sketch ESP32.

```
DEVICE_API_KEY=isi-kunci-rahasia-kalian
```

Buat kunci acak dengan perintah ini, lalu tempel hasilnya:

```powershell
node -e "console.log(require('crypto').randomBytes(24).toString('base64url'))"
```

`.env.local` sudah masuk `.gitignore`, jadi tidak ikut ter-upload ke GitHub. Setiap kali isi
`.env.local` diubah, hentikan server (Ctrl+C) lalu jalankan lagi.

## 2. Jalankan server untuk jaringan lokal

```powershell
npm install
npm run dev:lan
```

Perintah ini membuka server di port 3000 untuk semua perangkat di WiFi yang sama.
Buka `http://localhost:3000/uji-generator` di laptop untuk memastikan halaman tampil.

## 3. Cari IP laptop

```powershell
ipconfig
```

Lihat bagian **Wireless LAN adapter Wi-Fi**, baris **IPv4 Address**, misalnya `192.168.1.10`.
Abaikan adapter lain (Ethernet, CloudflareWARP, VirtualBox).

Alamat ini yang dipakai:

- di sketch ESP32: `http://192.168.1.10:3000/api/ingest`
- di HP (WiFi yang sama): `http://192.168.1.10:3000/uji-generator`

IP bisa berubah kalau laptop pindah WiFi atau router dinyalakan ulang. Cek lagi sebelum demo.

## 4. Izinkan Node.js di Windows Firewall

Saat `npm run dev:lan` pertama kali dijalankan, Windows biasanya menampilkan jendela
"Windows Defender Firewall has blocked some features". Centang **Private networks**, lalu
**Allow access**.

Kalau jendela itu tidak muncul atau terlanjur ditolak:

1. Buka **Start → Windows Security → Firewall & network protection →
   Allow an app through firewall**.
2. Klik **Change settings**, cari **Node.js JavaScript Runtime**.
3. Centang kolom **Private** (boleh lebih dari satu baris Node.js), klik **OK**.
4. Pastikan WiFi laptop berprofil **Private**: **Settings → Network & internet → Wi-Fi →
   (nama WiFi) → Network profile type → Private network**.

Tes dari HP: buka `http://192.168.1.10:3000/uji-generator`. Kalau tidak terbuka padahal di laptop
bisa, hampir pasti firewall atau profil jaringan masih Public.

## 5. Uji tanpa ESP32 (PowerShell)

Pakai `curl.exe`, bukan `curl` (di PowerShell `curl` adalah alias perintah lain). Ganti kunci dengan
isi `DEVICE_API_KEY` kalian. Jalankan sambil membuka halaman Monitor Turbin; angkanya muncul dalam
2 detik.

Kunci benar, balasan `200 {"ok":true,"id":1}`:

```powershell
curl.exe -i -X POST https://meunasah-siaga.vercel.app/ -H "Content-Type: application/json" -H "x-api-key: czd3k5w064febhn8g7yqtasmv9u21iox" -d '{\"device_id\":\"ms-01\",\"gen_voltage\":5.123,\"gen_current\":0.0123,\"rssi\":-61}'
```

Tanpa kunci, balasan `401 {"error":"Kunci API salah"}`:

```powershell
curl.exe -i -X POST http://localhost:3000/api/ingest -H "Content-Type: application/json" -d '{\"device_id\":\"ms-01\",\"gen_voltage\":5.123}'
```

Nilai salah (tegangan berupa teks), balasan `400 {"error":"gen_voltage harus angka antara 0 dan 30 V"}`:

```powershell
curl.exe -i -X POST http://localhost:3000/api/ingest -H "Content-Type: application/json" -H "x-api-key: isi-kunci-rahasia-kalian" -d '{\"device_id\":\"ms-01\",\"gen_voltage\":\"abc\"}'
```

Tanda `\"` diperlukan karena Windows PowerShell 5.1 (bawaan Windows) membuang tanda kutip ganda saat
meneruskan teks ke `curl.exe`. Ketiga perintah di atas sudah dicoba di PowerShell 5.1. Kalau memakai
PowerShell 7 (`pwsh`), hapus semua garis miring terbalik: `-d '{"device_id":"ms-01","gen_voltage":5.123}'`.

Data juga bisa dicek langsung di browser:

- `http://localhost:3000/api/device/latest`: data terakhir dan status `online`
  (`true` bila data terakhir kurang dari 10 detik lalu).
- `http://localhost:3000/api/device/readings?minutes=10`: data 10 menit terakhir.
- `http://localhost:3000/api/device/export?minutes=60`: unduh CSV 60 menit terakhir.

## 6. Halaman Monitor Turbin

- Angka besar: tegangan turbin terakhir (2 desimal). Badge **Turbin menghasilkan** (tegangan > 2 V
  dan arus > 1 mA), **Turbin berputar** (tegangan > 2 V, arus ≈ 0), atau **Turbin diam**. Status
  **Terhubung** (hijau) selama data terus masuk; berubah menjadi **Terputus · terakhir terlihat
  HH:MM:SS** setelah 10 detik tanpa data.
- Tiga kartu kecil: arus turbin (A, dengan mA di bawahnya), daya turbin (W = tegangan × arus,
  dengan mW di bawahnya), sinyal WiFi (dBm + kualitas Kuat/Sedang/Lemah).
- Grafik tegangan turbin dengan garis ambang 2 V dan pilihan 1 / 10 / 60 menit, ringkasan min,
  rata-rata, maks, daya maks (W + mW), dan jumlah data untuk rentang yang dipilih.
- **Unduh CSV**: file `monitor-turbin-YYYYMMDD-HHmm.csv` dengan kolom
  `tegangan_turbin_V;arus_turbin_mA;daya_turbin_mW;rssi_dBm;lampu;ldr`. Pemisah titik koma dan
  koma desimal, jadi langsung terbagi rapi per kolom di Excel berbahasa Indonesia.
- Halaman berhenti mengambil data saat tab tidak terlihat, dan lanjut lagi saat dibuka.

## 6b. Kontrol Lampu Otomatis

- Kartu **Kontrol Lampu** di Beranda: mode **Auto (gelap)** / **Selalu ON** / **Selalu OFF**, plus
  slider **Ambang cahaya**. Perubahan hanya lewat PIN admin; alat menerapkannya dalam ±2 detik
  lewat response `/api/ingest`.
- **Modul LDR LM393**: **VCC 3,3 V, GND, AO → GPIO34, DO → GPIO27 (opsional).**
  Jangan beri 5 V (output AO/DO bisa 5 V dan merusak ESP32). Modul ini **AO/DO tinggi saat terang,
  rendah saat gelap**; firmware memakai `LDR_DARK_LOW = true`. Default `LDR_USE_DO = false`:
  kontrol lampu memakai AO + slider web. Set `LDR_USE_DO = true` untuk memakai DO + potensiometer
  (slider web tidak dipakai); sesuaikan `DO_DARK_LEVEL` bila polaritas DO kebalik.
- **Relay** di GPIO25; relay 5 V optocoupler, kontak memutus +12 V LED. Jika modul relay aktif-LOW,
  ubah `RELAY_ACTIVE_LOW = true` di firmware (default `false` = aktif-HIGH).
- Mode Auto: gelap → relay ON, terang → relay OFF, dengan histeresis 150. Ambang yang diizinkan
  **250–3900** (di-clamp di firmware agar ujung rentang tetap bisa ON/OFF).
- Kontrol lampu tetap berjalan walau INA219 tidak terdeteksi; payload dikirim dengan V/I = 0.
- Tidak ada jadwal shalat/jam untuk lampu.
- LED yang dipakai: **Surya SLS 50N DC, 5 m, 12 V, 60 LED/m, ≤12 W/m, biru**.
  5 m = 60 W / 5 A; 3 m = 36 W / 3 A; 1,5 m = 18 W / 1,5 A. Untuk setup 1S, potong
  **1–1,5 m**; 3 m/5 m butuh 3S atau PSU 12 V. Fuse 3 A (≤1,5 m), 5 A (3 m), 7,5 A (5 m).
  Warna biru untuk dekorasi; lampu darurat sebaiknya putih/CW/WW.
- **Catatan arus turbin:** INA219 bawaan (0,1 Ω, kalibrasi 2 A) mengukur arus turbin. Jika arus
  turbin >2 A, pembacaan bisa **saturasi**; untuk akurasi gunakan INA226/shunt 0,05 Ω. LED 12 V
  ditarik dari baterai/boost, **tidak lewat INA219**; tetap tambah fuse/BMS di sisi baterai.

## 7. Buka dari internet dengan Cloudflare Quick Tunnel

Dipakai bila dosen atau anggota tim perlu membuka web dari luar WiFi yang sama. Tidak perlu akun
Cloudflare.

1. Pasang `cloudflared` sekali saja:

   ```powershell
   winget install --id Cloudflare.cloudflared
   ```

   Tutup lalu buka lagi PowerShell setelah memasang.

2. Pastikan `npm run dev:lan` sedang berjalan, lalu di jendela PowerShell kedua:

   ```powershell
   cloudflared tunnel --url http://localhost:3000
   ```

3. Tunggu baris berisi alamat seperti `https://kata-kata-acak.trycloudflare.com`. Bagikan alamat
   itu dan tambahkan `/uji-generator` di belakangnya.

Catatan:

- Alamat **berubah setiap kali** `cloudflared` dijalankan ulang. Kirim ulang alamat baru ke dosen.
- Laptop harus **tetap menyala dan terhubung internet**, serta `npm run dev:lan` dan `cloudflared`
  tetap berjalan. Matikan mode sleep laptop selama demo.
- ESP32 tetap mengirim ke IP lokal laptop (langkah 3), bukan ke alamat trycloudflare.
- Siapa pun yang tahu alamatnya bisa melihat halaman. Kirim data hanya dengan kunci API yang benar.

## Masalah umum

| Gejala | Penyebab dan solusi |
| --- | --- |
| "Belum ada data dari ESP32" | ESP32 belum mengirim. Cek Serial Monitor: WiFi tersambung? Kode balasan HTTP? |
| ESP32 dapat kode `-1` / connection refused | Alamat server salah atau firewall. Cek IP (langkah 3) dan firewall (langkah 4). |
| ESP32 dapat `401` | Kunci di sketch tidak sama dengan `DEVICE_API_KEY`, atau server belum dijalankan ulang setelah `.env.local` diubah. |
| ESP32 dapat `400` | Isi JSON salah. Pesan error di balasan menyebut kolom mana yang salah. |
| Status "Terputus" padahal ESP32 menyala | Lebih dari 10 detik tanpa data. Cek WiFi ESP32 dan Serial Monitor. |
| HP tidak bisa membuka `http://IP:3000` | Firewall, profil jaringan Public, atau HP tidak di WiFi yang sama. |
