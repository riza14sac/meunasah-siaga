/*
  MEUNASAH-SIAGA - Monitor baterai + kontrol lampu otomatis
  Kelompok 07 TIK306

  Papan   : ESP32 DevKit (atau ESP32-C3 Super Mini, ganti SDA_PIN / SCL_PIN di bawah)
  Sensor  : INA219 (0x40) di jalur baterai, LDR di GPIO34, relay di GPIO25.
  Library : "Adafruit INA219" (pasang lewat Library Manager)
            WiFi.h dan HTTPClient.h sudah bawaan board ESP32

  Sambungan:
    INA219 VCC  -> ESP32 3V3
    INA219 GND  -> ESP32 GND
    INA219 SDA  -> ESP32 SDA_PIN
    INA219 SCL  -> ESP32 SCL_PIN
    INA219 VIN+ / VIN- -> jalur baterai (seri)
    LDR         -> 3V3 -- LDR -- GPIO34 -- 10k -- GND
    Relay IN    -> GPIO25
    Relay VCC   -> 5 V (modul powerbank)
    Relay GND   -> GND (sama dengan ESP32)
    Relay COM   -> +12 V LED (dari boost)
    Relay NO    -> LED +
    LED -       -> GND

  Cara kerja:
    - INA219 dibaca tiap 200 ms, dirata-rata, dikirim tiap INTERVAL_KIRIM_MS.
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

// ESP32 DevKit: SDA 21, SCL 22.  ESP32-C3 Super Mini: contoh SDA 4, SCL 5.
const int SDA_PIN = 21;
const int SCL_PIN = 22;

const int RELAY_PIN = 25;
const int LDR_PIN = 34;
// Banyak modul relay aktif-LOW (IN=LOW -> relay ON). Ubah jika modulmu aktif-HIGH.
const bool RELAY_ACTIVE_LOW = false;

const unsigned long INTERVAL_BACA_MS  = 200;    // baca INA219
const unsigned long INTERVAL_LAMPU_MS = 500;    // baca LDR / kontrol relay
const unsigned long INTERVAL_KIRIM_MS = 2000;   // kirim ke web
// =====================================================

// Batas baterai 1S untuk membuang bacaan INA219 yang mustahil.
const float V_MIN = 2.5;
const float V_MAX = 4.3;
const float I_MIN = -5.0;
const float I_MAX = 5.0;
const float MAX_STEP_V = 0.5;
const float MAX_STEP_I = 1.0;
const int LDR_HYSTERESIS = 150;
const int LDR_THRESHOLD_DEFAULT = 1800;

Adafruit_INA219 ina219;   // alamat default 0x40
bool inaSiap = false;

float jumlahV = 0, jumlahA = 0;
int jumlahSampel = 0;
float terakhirV = -1, terakhirA = 0;

String lampMode = "auto";
int ldrThreshold = LDR_THRESHOLD_DEFAULT;
int ldrValue = 0;
bool lampOn = false;

unsigned long bootMs = 0;
unsigned long terakhirBaca = 0;
unsigned long terakhirLampu = 0;
unsigned long terakhirKirim = 0;
unsigned long terakhirCobaWiFi = 0;

void setRelay(bool on) {
  digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}

void sambungWiFi() {
  Serial.printf("Menyambung ke WiFi \"%s\" ...\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long mulai = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - mulai < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("WiFi tersambung. IP ESP32: %s, sinyal %d dBm\n",
                  WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  } else {
    Serial.println("WiFi belum tersambung, nanti dicoba lagi.");
  }
}

int readLdr() {
  long sum = 0;
  for (int i = 0; i < 5; i++) sum += analogRead(LDR_PIN);
  return sum / 5;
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
  } else {
    // Gelap = nilai ADC tinggi (LDR di sisi 3V3).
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
    if (e > s) {
      String mode = resp.substring(s, e);
      if (mode == "auto" || mode == "on" || mode == "off") lampMode = mode;
    }
  }
  int t = resp.indexOf("\"ldr_threshold\":");
  if (t >= 0) {
    int v = resp.substring(t + 16).toInt();
    if (v >= 100 && v <= 4000) ldrThreshold = v;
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

  http.setTimeout(5000);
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
  Serial.begin(115200);
  delay(500);
  Serial.println("\nMEUNASAH-SIAGA - monitor baterai + lampu otomatis");

  pinMode(RELAY_PIN, OUTPUT);
  setRelay(false);
  pinMode(LDR_PIN, INPUT);
  analogReadResolution(12);
  bootMs = millis();

  Wire.begin(SDA_PIN, SCL_PIN);
  inaSiap = ina219.begin(&Wire);
  if (inaSiap) {
    Serial.println("INA219 terdeteksi (0x40).");
  } else {
    Serial.println("INA219 TIDAK terdeteksi. Kontrol lampu tetap jalan; cek kabel nanti.");
  }

  sambungWiFi();
}

void loop() {
  unsigned long sekarang = millis();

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
    applyLamp(ldrValue);
  }

  // Baca INA219 tiap 200 ms; buang bacaan mustahil/lonjakan
  if (sekarang - terakhirBaca >= INTERVAL_BACA_MS) {
    terakhirBaca = sekarang;
    if (inaSiap) {
      float bus_V = ina219.getBusVoltage_V();
      float arus_A = ina219.getCurrent_mA() / 1000.0;
      bool wajar = !isnan(bus_V) && !isnan(arus_A)
                && bus_V >= V_MIN && bus_V <= V_MAX
                && arus_A >= I_MIN && arus_A <= I_MAX
                && (terakhirV < 0 || fabs(bus_V - terakhirV) <= MAX_STEP_V)
                && (terakhirV < 0 || fabs(arus_A - terakhirA) <= MAX_STEP_I);
      if (wajar) {
        jumlahV += bus_V;
        jumlahA += arus_A;
        jumlahSampel++;
        terakhirV = bus_V;
        terakhirA = arus_A;
      }
    }
  }

  // Kirim rata-rata tiap 2 detik (tetap kirim walau INA219 gagal)
  if (sekarang - terakhirKirim >= INTERVAL_KIRIM_MS) {
    terakhirKirim = sekarang;

    if (!inaSiap) {
      inaSiap = ina219.begin(&Wire);   // coba lagi, siapa tahu kabel baru dibetulkan
    }

    float rataV = jumlahSampel > 0 ? jumlahV / jumlahSampel : 0;
    float rataA = jumlahSampel > 0 ? jumlahA / jumlahSampel : 0;

    int kode = kirimKeWeb(rataV, rataA, ldrValue);
    Serial.printf("V=%.3f V | I=%.1f mA | LDR=%d | lampu=%s | mode=%s | kirim: %d %s\n",
                  rataV, rataA * 1000.0, ldrValue, lampOn ? "ON" : "OFF", lampMode.c_str(), kode,
                  (kode >= 200 && kode < 300) ? "OK" : "GAGAL");

    jumlahV = 0;
    jumlahA = 0;
    jumlahSampel = 0;
  }
}
