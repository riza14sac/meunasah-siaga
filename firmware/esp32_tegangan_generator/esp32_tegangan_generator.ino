/*
  MEUNASAH-SIAGA - Monitor turbin + kontrol lampu otomatis
  Kelompok 07 TIK306

  Papan   : ESP32 DevKit. ESP32-C3 Super Mini: ganti SDA/SCL DAN RELAY_PIN/LDR_PIN
            (GPIO25/34 tidak tersedia di C3).
  Sensor  : INA219 (0x40) di keluaran turbin, LDR di GPIO34, relay di GPIO25.
  Library : "Adafruit INA219" (pasang lewat Library Manager)
            WiFi.h dan HTTPClient.h sudah bawaan board ESP32

  Sambungan:
    INA219 VCC  -> ESP32 3V3
    INA219 GND  -> ESP32 GND
    INA219 SDA  -> ESP32 SDA_PIN
    INA219 SCL  -> ESP32 SCL_PIN
    INA219 VIN+ / VIN- -> keluaran turbin: Turbin + -> VIN+, VIN- -> Modul Cas input +
    LDR module  -> VCC 3V3, GND GND, AO -> GPIO34; DO -> GPIO27 (opsional).
                   JANGAN beri 5 V: output AO/DO bisa 5 V dan merusak ESP32.
                   Modul LM393: AO tinggi saat terang, rendah saat gelap;
                   DO juga tinggi saat terang, rendah saat gelap.
    Relay IN    -> GPIO25
    Relay VCC   -> 5 V (modul powerbank)
    Relay GND   -> GND (sama dengan ESP32)
    Relay COM   -> +12 V LED (dari boost)
    Relay NO    -> LED +
    LED -       -> GND

  Cara kerja:
    - INA219 dibaca tiap 200 ms, difilter median-3, dirata-rata, dikirim tiap 2 detik.
    - LDR dibaca tiap 500 ms; mode auto: gelap -> relay ON, terang -> relay OFF.
    - Mode (auto/on/off) dan threshold diterima dari response /api/ingest.
    - Jika INA219 gagal, kontrol lampu tetap jalan dan payload dikirim dengan V/I = 0.
    - Semua hasil dicetak di Serial Monitor (115200 baud).
*/

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <Adafruit_INA219.h>
#include <math.h>

// ================== UBAH BAGIAN INI ==================
const char* WIFI_SSID = "NAMA_WIFI";
const char* WIFI_PASS = "PASSWORD_WIFI";

// Web jalan di laptop : "http://IP_LAPTOP:3000/api/ingest"  (IP dari ipconfig, contoh 192.168.1.10)
// Web sudah di cloud  : "https://nama-proyek.vercel.app/api/ingest"
const char* SERVER_URL = "http://IP_LAPTOP:3000/api/ingest";

// Harus sama persis dengan DEVICE_API_KEY di file .env.local web
const char* API_KEY = "ISI_DEVICE_API_KEY";

const char* DEVICE_ID = "ms-01";

// ESP32 DevKit: SDA 21, SCL 22.  ESP32-C3 Super Mini: SDA 4, SCL 5, dan ganti RELAY/LDR.
const int SDA_PIN = 21;
const int SCL_PIN = 22;

const int RELAY_PIN = 25;
const int LDR_PIN = 34;
const int DO_PIN = 27;
// Set true jika modul relay aktif-LOW (IN=LOW -> relay ON).
// Set false jika modul relay aktif-HIGH. Ukur/tes sebelum dipakai.
const bool RELAY_ACTIVE_LOW = false;

const unsigned long INTERVAL_BACA_MS  = 200;    // baca INA219
const unsigned long INTERVAL_LAMPU_MS = 500;    // baca LDR / kontrol relay
const unsigned long INTERVAL_KIRIM_MS = 2000;   // kirim ke web
// =====================================================

// Batas keluaran turbin (INA219 di VIN+) untuk membuang bacaan mustahil.
const float V_MIN = 0.0;
const float V_MAX = 30.0;
const float I_MIN = -5.0;
const float I_MAX = 5.0;
const int LDR_HYSTERESIS = 150;
const int LDR_THRESHOLD_DEFAULT = 1800;
// Modul LM393: AO tinggi saat terang, rendah saat gelap. Set false jika kebalik.
const bool LDR_DARK_LOW = true;
// false = kontrol lampu pakai AO + slider web (default).
// true  = kontrol lampu pakai DO + potensiometer modul; slider web tidak dipakai.
const bool LDR_USE_DO = false;
// Level DO saat gelap. Modul LM393 umumnya LOW saat gelap; set HIGH jika kebalik.
const bool DO_DARK_LEVEL = LOW;

Adafruit_INA219 ina219;   // alamat default 0x40
bool inaSiap = false;

float jumlahV = 0, jumlahA = 0;
int jumlahSampel = 0;

// Filter median-3: spike tunggal dibuang, perubahan beban yang bertahan lolos.
float bufV[3] = {0, 0, 0};
float bufI[3] = {0, 0, 0};
bool bufInit = false;

String lampMode = "auto";
int ldrThreshold = LDR_THRESHOLD_DEFAULT;
int ldrValue = 0;
int doState = 1;
bool doDark = false;
bool lampOn = false;
bool wifiDilaporkan = false;

unsigned long bootMs = 0;
unsigned long terakhirBaca = 0;
unsigned long terakhirLampu = 0;
unsigned long terakhirKirim = 0;
unsigned long terakhirCobaWiFi = 0;

void setRelay(bool on) {
  digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}

void mulaiWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("WiFi: mulai menyambung...");
}

int readLdr() {
  long sum = 0;
  for (int i = 0; i < 5; i++) sum += analogRead(LDR_PIN);
  return sum / 5;
}

float median3(const float a[3]) {
  float x = a[0], y = a[1], z = a[2];
  if ((x <= y && y <= z) || (z <= y && y <= x)) return y;
  if ((y <= x && x <= z) || (z <= x && x <= y)) return x;
  return z;
}

void pushRaw(float v, float i) {
  if (!bufInit) {
    for (int k = 0; k < 3; k++) {
      bufV[k] = v;
      bufI[k] = i;
    }
    bufInit = true;
    return;
  }
  bufV[0] = bufV[1];
  bufV[1] = bufV[2];
  bufV[2] = v;
  bufI[0] = bufI[1];
  bufI[1] = bufI[2];
  bufI[2] = i;
}

void applyLamp(int ldr) {
  // Saat boot, tahan relay OFF sebentar agar tidak mengejutkan.
  if (millis() - bootMs < 2000) {
    lampOn = false;
    setRelay(false);
    return;
  }
  if (lampMode == "on") {
    lampOn = true;
  } else if (lampMode == "off") {
    lampOn = false;
  } else if (LDR_USE_DO) {
    // Pakai DO + potensiometer modul; AO tetap dikirim untuk tampilan.
    lampOn = doDark;
  } else if (LDR_DARK_LOW) {
    // Modul LM393: terang = AO tinggi, gelap = AO rendah.
    int onAt = max(ldrThreshold - LDR_HYSTERESIS, 0);
    int offAt = min(ldrThreshold + LDR_HYSTERESIS, 4095);
    if (ldr <= onAt) lampOn = true;
    else if (ldr >= offAt) lampOn = false;
  } else {
    // LDR pasif: gelap = ADC tinggi.
    int onAt = min(ldrThreshold + LDR_HYSTERESIS, 4095);
    int offAt = max(ldrThreshold - LDR_HYSTERESIS, 0);
    if (ldr >= onAt) lampOn = true;
    else if (ldr <= offAt) lampOn = false;
  }
  setRelay(lampOn);
}

void parseConfig(const String &resp) {
  int m = resp.indexOf("\"lamp_mode\":\"");
  if (m >= 0) {
    int s = m + 13;
    int e = resp.indexOf('"', s);
    if (e > s) {
      String mode = resp.substring(s, e);
      if (mode == "auto" || mode == "on" || mode == "off") lampMode = mode;
    }
  }
  int t = resp.indexOf("\"ldr_threshold\":");
  if (t >= 0) {
    int v = resp.substring(t + 16).toInt();
    if (v >= 250 && v <= 3900) ldrThreshold = v;
  }
}

int kirimKeWeb(float volt, float amp, int ldr) {
  if (WiFi.status() != WL_CONNECTED) return -1;

  char body[192];
  snprintf(body, sizeof(body),
           "{\"device_id\":\"%s\",\"gen_voltage\":%.3f,\"gen_current\":%.4f,\"rssi\":%d,\"lamp_on\":%d,\"ldr\":%d}",
           DEVICE_ID, volt, amp, (int)WiFi.RSSI(), lampOn ? 1 : 0, ldr);

  HTTPClient http;
  WiFiClient klienBiasa;
  WiFiClientSecure klienAman;
  bool pakaiHttps = strncmp(SERVER_URL, "https", 5) == 0;

  bool siap;
  if (pakaiHttps) {
    klienAman.setInsecure();   // cukup untuk tugas kuliah; sertifikat tidak diperiksa
    siap = http.begin(klienAman, SERVER_URL);
  } else {
    siap = http.begin(klienBiasa, SERVER_URL);
  }
  if (!siap) return -2;

  http.setTimeout(2000);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-api-key", API_KEY);
  int kode = http.POST((uint8_t*)body, strlen(body));
  if (kode >= 200 && kode < 300) {
    parseConfig(http.getString());
  } else if (kode > 0) {
    Serial.printf("Balasan server: %s\n", http.getString().c_str());
  }
  http.end();
  return kode;
}

void setup() {
  // Relay OFF paling awal, sebelum Serial/delay, agar tidak sempat aktif.
  pinMode(RELAY_PIN, OUTPUT);
  setRelay(false);

  Serial.begin(115200);
  delay(500);
  Serial.println("\nMEUNASAH-SIAGA - monitor turbin + lampu otomatis");

  pinMode(LDR_PIN, INPUT);
  pinMode(DO_PIN, INPUT);
  analogReadResolution(12);
  bootMs = millis();

  Wire.begin(SDA_PIN, SCL_PIN);
  inaSiap = ina219.begin(&Wire);
  if (inaSiap) {
    Serial.println("INA219 terdeteksi (0x40).");
  } else {
    Serial.println("INA219 TIDAK terdeteksi. Kontrol lampu tetap jalan; cek kabel nanti.");
  }

  // Jangan blokir 15 detik: loop harus segera mengontrol lampu.
  mulaiWiFi();
}

void loop() {
  unsigned long sekarang = millis();

  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiDilaporkan) {
      Serial.printf("WiFi tersambung. IP ESP32: %s, sinyal %d dBm\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
      wifiDilaporkan = true;
    }
  } else {
    wifiDilaporkan = false;
  }

  // Coba sambung ulang WiFi tiap 10 detik kalau putus
  if (WiFi.status() != WL_CONNECTED && sekarang - terakhirCobaWiFi >= 10000) {
    terakhirCobaWiFi = sekarang;
    Serial.println("WiFi putus, menyambung ulang...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }

  // Kontrol lampu (tidak bergantung pada INA219)
  if (sekarang - terakhirLampu >= INTERVAL_LAMPU_MS) {
    terakhirLampu = sekarang;
    ldrValue = readLdr();
    doState = digitalRead(DO_PIN);
    doDark = (doState == DO_DARK_LEVEL);
    applyLamp(ldrValue);
  }

  // Baca INA219 tiap 200 ms; median-3 + batas absolut.
  if (sekarang - terakhirBaca >= INTERVAL_BACA_MS) {
    terakhirBaca = sekarang;
    if (inaSiap) {
      float bus_V = ina219.getBusVoltage_V();
      float arus_A = ina219.getCurrent_mA() / 1000.0;
      pushRaw(bus_V, arus_A);
      float medV = median3(bufV);
      float medA = median3(bufI);
      bool wajar = !isnan(medV) && !isnan(medA)
                && medV >= V_MIN && medV <= V_MAX
                && medA >= I_MIN && medA <= I_MAX;
      if (wajar) {
        jumlahV += medV;
        jumlahA += medA;
        jumlahSampel++;
      }
    }
  }

  // Kirim rata-rata tiap 2 detik (tetap kirim walau INA219 gagal)
  if (sekarang - terakhirKirim >= INTERVAL_KIRIM_MS) {
    terakhirKirim = sekarang;

    if (!inaSiap) {
      if (ina219.begin(&Wire)) {
        inaSiap = true;
        bufInit = false;   // jangan pakai sampel lama setelah reinit
        Serial.println("INA219 terdeteksi setelah reinit.");
      }
    }

    float rataV = jumlahSampel > 0 ? jumlahV / jumlahSampel : 0;
    float rataA = jumlahSampel > 0 ? jumlahA / jumlahSampel : 0;

    int kode = kirimKeWeb(rataV, rataA, ldrValue);
    Serial.printf("V=%.3f V | I=%.1f mA | LDR=%d | DO=%d | lampu=%s | mode=%s | kirim: %d %s\n",
                  rataV, rataA * 1000.0, ldrValue, doState, lampOn ? "ON" : "OFF", lampMode.c_str(), kode,
                  (kode >= 200 && kode < 300) ? "OK" : "GAGAL");

    jumlahV = 0;
    jumlahA = 0;
    jumlahSampel = 0;
  }
}
