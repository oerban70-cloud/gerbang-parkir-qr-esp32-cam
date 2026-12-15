/*
 * Video YouTube (Short): https://www.youtube.com/shorts/U1F8uYibpNY
 * Channel: Sagalana — https://www.youtube.com/@sagalana8347
 */

// Gerbang Parkir QR — ESP32-CAM AI Thinker membaca QR code, palang
// gerbang terbuka otomatis untuk kode yang terdaftar.
//
// Cara kerja:
//  - Kamera OV2640 di board ESP32-CAM memotret terus-menerus (task
//    pembaca QR di core 1, library ESP32QRCodeReader + quirc).
//  - Pengendara menunjukkan QR code di layar ponsel ke kamera.
//    Isi QR yang valid diawali "PARKIR-" (allowlist awalan).
//  - QR valid   -> servo SG90 memutar palang 90 derajat (terbuka),
//    LED hijau menyala, buzzer bip singkat, LCD I2C menulis
//    "SILAKAN MASUK". Setelah 5 detik palang menutup lagi.
//  - QR tidak valid / tidak dikenal -> LED merah menyala, buzzer
//    berbunyi panjang 1 detik, palang tetap tertutup.
//  - Tanpa QR di depan kamera, tidak ada bunyi atau gerakan apa pun
//    (library hanya mengantre hasil bila ada QR terdeteksi di frame).
//  - Opsional: USE_TELEGRAM 1 mengirim pesan "Gerbang dibuka: <kode>"
//    ke Telegram setiap ada QR valid (butuh WiFi + bot Telegram).
//
// Wiring (board AI Thinker ESP32-CAM, pin kamera JANGAN diubah):
//  - Kamera OV2640 : pin data/kontrol sudah tetap di board
//    (XCLK 0, D0-D7 5/18/19/21/36/39/34/35, VSYNC 25, HREF 23,
//    PCLK 22, SDA 26, SCL 27, PWDN 32) — jangan diubah.
//  - Servo SG90    : kabel sinyal (oranye) -> GPIO13,
//    kabel merah -> 5V, kabel coklat -> GND.
//    Servo digerakkan PWM LEDC 50 Hz langsung via API LEDC ESP-IDF
//    (timer 1, channel 2, low-speed mode) — sengaja TIDAK pakai
//    library ESP32Servo, karena library itu mengambil channel LEDC
//    bebas dan bisa merebut channel 0 (high-speed) yang dipakai
//    kamera untuk clock XCLK; API lama ledcSetup/ledcAttachPin juga
//    sudah dihapus di ESP32 core 4.x.
//  - Buzzer aktif  : + -> GPIO12, - -> GND (HIGH = bunyi).
//  - LED merah     : anoda -> GPIO2 (seri resistor 220 ohm ke GND).
//  - LED hijau     : anoda -> GPIO4 (seri resistor 220 ohm ke GND).
//  - LCD 16x2 I2C  : SDA -> GPIO15, SCL -> GPIO14, VCC 5V, GND.
//    Alamat I2C 0x27 (bila layar kosong, coba 0x3F).
//  - Catu          : 5V 2A ke pin 5V/GND board (USB serial saat
//    upload sketch, lalu catu 5V langsung).
//  - CATATAN: GPIO15 adalah pin strapping (MTDO). Backpack LCD punya
//    pull-up ke VCC sehingga SDA tertahan HIGH saat boot; bila board
//    gagal boot, lepas dulu konektor LCD, nyalakan board, lalu pasang
//    lagi — atau pindah SDA ke pin bebas lain dan sesuaikan
//    PIN_LCD_SDA di bawah.
//
// Library yang dibutuhkan:
//  - ESP32QRCodeReader 1.1.0 (clone dari
//    https://github.com/alvarowolfx/ESP32QRCodeReader — TIDAK ada di
//    Library Manager; foldernya disertakan di libraries/ repo ini)
//  - esp_camera (sudah termasuk di ESP32 core 4.0.0, tanpa install)
//  - LiquidCrystal_I2C 1.1.2
//  - UniversalTelegramBot 1.3.0 + ArduinoJson 6.21.5
//    (hanya bila USE_TELEGRAM 1).
// Compile: arduino-cli compile --fqbn esp32:esp32:esp32cam GerbangParkirQr
// (terverifikasi 7 Des 2026: lihat README.md untuk angka pastinya,
//  ESP32 core 4.0.0, arduino-cli 1.6.0)

#include <Arduino.h>
#include <ESP32QRCodeReader.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <driver/ledc.h>

// ---------- KONFIGURASI ----------
#define USE_TELEGRAM 0  // 1 = kirim pesan ke Telegram tiap QR valid, 0 = tanpa Telegram

#define PIN_SERVO 13    // sinyal PWM servo SG90 (palang gerbang)
#define PIN_BUZZER 12   // buzzer aktif HIGH
#define PIN_LED_MERAH 2   // LED merah: QR ditolak (seri resistor 220 ohm)
#define PIN_LED_HIJAU 4   // LED hijau: QR diterima (seri resistor 220 ohm)
#define PIN_LCD_SDA 15  // SDA LCD I2C (tanpa kartu SD, pin ini bebas)
#define PIN_LCD_SCL 14  // SCL LCD I2C (tanpa kartu SD, pin ini bebas)

#define ALAMAT_LCD 0x27  // alamat I2C backpack LCD (coba 0x3F bila kosong)
#define LEBAR_LCD 16     // LCD 16 kolom
#define TINGGI_LCD 2     // LCD 2 baris

#define PREFIX_QR "PARKIR-"  // QR valid HARUS diawali teks ini
#define PANJANG_PREFIX 7     // panjang "PARKIR-"

#define SUDUT_TUTUP 0    // palang tertutup (servo 0 derajat)
#define SUDUT_BUKA 90    // palang terbuka (servo 90 derajat)
#define PULSA_TUTUP_US 1000  // lebar pulsa servo 0 derajat (mikrodetik)
#define PULSA_BUKA_US 1500   // lebar pulsa servo 90 derajat (mikrodetik)
#define FREKUENSI_SERVO_HZ 50  // servo analog: 50 Hz (periode 20 ms)
#define RESOLUSI_PWM_BIT 12    // resolusi LEDC 12 bit (0..4095)

#define BEEP_SINGKAT_MS 150    // buzzer bip saat QR diterima
#define BEEP_PANJANG_MS 1000   // buzzer panjang saat QR ditolak
#define WAKTU_BUKA_MS 5000     // palang terbuka selama ini sebelum menutup
#define COOLDOWN_TOLAK_MS 3000  // abaikan QR yang sama selama ini sesudah ditolak
#define COOLDOWN_BUKA_MS 8000   // abaikan QR yang sama selama ini sesudah dibuka

const char *WIFI_SSID = "NAMA_WIFI";
const char *WIFI_PASS = "PASSWORD_WIFI";
const char *BOT_TOKEN = "TOKEN_BOT_TELEGRAM";
const char *CHAT_ID = "CHAT_ID_TELEGRAM";

// ---------- OBJEK GLOBAL ----------
ESP32QRCodeReader pembacaQr(CAMERA_MODEL_AI_THINKER);
LiquidCrystal_I2C lcd(ALAMAT_LCD, LEBAR_LCD, TINGGI_LCD);

String qrTerakhir = "";            // isi QR terakhir yang diproses
unsigned long qrTerakhirKapan = 0;  // millis() QR terakhir diproses
bool gerbangTerbuka = false;       // palang sedang terbuka atau tidak

#if USE_TELEGRAM
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
WiFiClientSecure telegramClient;
UniversalTelegramBot bot(BOT_TOKEN, telegramClient);

void kirimTelegram(const String &pesan) {
  if (WiFi.status() != WL_CONNECTED) return;
  bot.sendMessage(CHAT_ID, pesan, "");
}

void sambungWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long mulai = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - mulai < 20000) {
    delay(250);
  }
}
#else
void kirimTelegram(const String &) {}
void sambungWiFi() {}
#endif

// ---------- LCD ----------
// Tulis dua baris ke LCD (baris dipotong ke 16 karakter).
void lcdTampilkan(const char *baris1, const char *baris2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(baris1);
  lcd.setCursor(0, 1);
  lcd.print(baris2);
}

// ---------- Buzzer ----------
// Bunyikan buzzer selama durasi tertentu (blocking sebentar, sengaja:
// bunyi harus selesai sebelum aksi berikutnya).
void bunyiBuzzer(unsigned long durasiMs) {
  digitalWrite(PIN_BUZZER, HIGH);
  delay(durasiMs);
  digitalWrite(PIN_BUZZER, LOW);
}

// ---------- Servo (LEDC mentah ESP-IDF: timer 1, channel 2) ----------
// Kamera memakai timer 0 + channel 0 (high-speed) untuk clock XCLK,
// jadi servo sengaja memakai timer 1 + channel 2 (low-speed) supaya
// tidak pernah berebut dengan kamera.
// Ubah lebar pulsa (mikrodetik) menjadi nilai duty LEDC 12 bit.
uint32_t pulsaKeDuty(uint32_t pulsaUs) {
  const uint32_t periodeUs = 1000000UL / FREKUENSI_SERVO_HZ;  // 20000 us
  const uint32_t maksDuty = (1UL << RESOLUSI_PWM_BIT) - 1;    // 4095
  return pulsaUs * maksDuty / periodeUs;
}

void servoMulai() {
  ledc_timer_config_t konfigurasiTimer = {
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .duty_resolution = LEDC_TIMER_12_BIT,
    .timer_num = LEDC_TIMER_1,
    .freq_hz = FREKUENSI_SERVO_HZ,
    .clk_cfg = LEDC_AUTO_CLK,
  };
  ledc_timer_config(&konfigurasiTimer);
  ledc_channel_config_t konfigurasiKanal = {
    .gpio_num = PIN_SERVO,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel = LEDC_CHANNEL_2,
    .timer_sel = LEDC_TIMER_1,
    .duty = 0,
    .hpoint = 0,
  };
  ledc_channel_config(&konfigurasiKanal);
}

void servoKeSudut(int sudut) {
  uint32_t pulsaUs = map(sudut, SUDUT_TUTUP, 180, PULSA_TUTUP_US, 2000);
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2, pulsaKeDuty(pulsaUs));
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2);
}

// ---------- Validasi QR ----------
// QR valid bila hasil decode OK dan isinya diawali "PARKIR-".
bool qrValid(const String &isi) {
  return isi.startsWith(PREFIX_QR) && isi.length() > PANJANG_PREFIX;
}

// ---------- Satu kejadian QR ----------
// QR diterima: palang naik, LED hijau, bip singkat, LCD "SILAKAN MASUK".
void bukaGerbang(const String &isi) {
  Serial.print("QR valid, gerbang dibuka: ");
  Serial.println(isi);
  gerbangTerbuka = true;
  lcdTampilkan("SILAKAN MASUK", isi.substring(0, LEBAR_LCD).c_str());
  digitalWrite(PIN_LED_HIJAU, HIGH);
  bunyiBuzzer(BEEP_SINGKAT_MS);
  servoKeSudut(SUDUT_BUKA);
  kirimTelegram("Gerbang dibuka: " + isi);
  delay(WAKTU_BUKA_MS);
  servoKeSudut(SUDUT_TUTUP);
  digitalWrite(PIN_LED_HIJAU, LOW);
  gerbangTerbuka = false;
  lcdTampilkan("TEMPEL QR CODE", "DI DEPAN KAMERA");
  Serial.println("Palang menutup lagi.");
}

// QR ditolak: LED merah + buzzer panjang, palang tetap tertutup.
void tolakAkses(const String &isi) {
  Serial.print("QR ditolak: ");
  Serial.println(isi);
  lcdTampilkan("QR TIDAK VALID", "PALANG TETAP TUTUP");
  digitalWrite(PIN_LED_MERAH, HIGH);
  bunyiBuzzer(BEEP_PANJANG_MS);
  digitalWrite(PIN_LED_MERAH, LOW);
  lcdTampilkan("TEMPEL QR CODE", "DI DEPAN KAMERA");
}

// ---------- Task pembaca QR (core 1) ----------
// Library hanya mengantre hasil bila ada QR terdeteksi di frame;
// tanpa QR di depan kamera, task ini diam (tidak ada bunyi/gerakan).
void tugasBacaQr(void *parameter) {
  (void)parameter;
  struct QRCodeData hasil;
  while (true) {
    if (pembacaQr.receiveQrCode(&hasil, 100)) {
      String isi = String((const char *)hasil.payload);
      unsigned long sekarang = millis();
      // Abaikan QR yang sama persis bila masih dalam masa cooldown
      // (satu QR yang ditahan di depan kamera tidak boleh memicu
      // buka/tolak berulang-ulang).
      unsigned long cooldown = gerbangTerbuka ? COOLDOWN_BUKA_MS : COOLDOWN_TOLAK_MS;
      if (isi == qrTerakhir && sekarang - qrTerakhirKapan < cooldown) {
        vTaskDelay(100 / portTICK_PERIOD_MS);
        continue;
      }
      qrTerakhir = isi;
      qrTerakhirKapan = sekarang;
      if (hasil.valid && qrValid(isi)) {
        bukaGerbang(isi);
      } else {
        tolakAkses(isi);
      }
    }
    vTaskDelay(100 / portTICK_PERIOD_MS);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_MERAH, OUTPUT);
  pinMode(PIN_LED_HIJAU, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_LED_MERAH, LOW);
  digitalWrite(PIN_LED_HIJAU, LOW);

  // Servo: PWM 50 Hz di timer 1 / channel 2 (timer 0 + channel 0
  // dipakai kamera untuk clock XCLK — jangan dipakai servo).
  servoMulai();
  servoKeSudut(SUDUT_TUTUP);

  // LCD I2C di pin 15 (SDA) / 14 (SCL).
  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcdTampilkan("TEMPEL QR CODE", "DI DEPAN KAMERA");

  // Kamera + pembaca QR. setup() gagal bila PSRAM tidak ada
  // (ESP32-CAM AI Thinker punya PSRAM, jadi selalu OK).
  QRCodeReaderSetupErr hasilKamera = pembacaQr.setup();
  if (hasilKamera != SETUP_OK) {
    Serial.printf("Kamera gagal mulai, kode %d\n", hasilKamera);
    lcdTampilkan("KAMERA GAGAL", "PERIKSA BOARD");
    return;
  }
  pembacaQr.beginOnCore(1);
  xTaskCreate(tugasBacaQr, "tugasBacaQr", 4 * 1024, NULL, 4, NULL);
  sambungWiFi();
  Serial.println("Gerbang parkir QR siap.");
}

void loop() {
  // Semua kerja terjadi di task pembaca QR (core 1); loop utama
  // hanya menunggu supaya watchdog tetap terlayani.
  delay(100);
}
