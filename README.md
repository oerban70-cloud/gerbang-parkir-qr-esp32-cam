# Gerbang Parkir QR — ESP32-CAM + Servo SG90

Tiket parkir hilang, dendanya lima puluh ribu rupiah. Gerbang ini tidak
pakai tiket kertas lagi: cukup tunjukkan QR code di layar ponsel ke kamera,
palang gerbang terbuka sendiri.

Video Short-nya: https://www.youtube.com/shorts/U1F8uYibpNY

## Cara kerja

1. Kamera OV2640 di board ESP32-CAM memotret terus-menerus (task pembaca
   QR di core 1, library ESP32QRCodeReader + quirc).
2. Pengendara menunjukkan QR code di layar ponsel ke kamera.
3. QR valid — isinya diawali `PARKIR-` — langsung membuka palang:
   servo SG90 memutar palang 90 derajat, LED hijau menyala, buzzer bip
   singkat, LCD I2C menulis `SILAKAN MASUK`. Setelah 5 detik palang
   menutup lagi.
4. QR tidak valid atau tidak dikenal — LED merah menyala, buzzer berbunyi
   panjang 1 detik, palang tetap tertutup.
5. Tanpa QR di depan kamera, tidak ada bunyi atau gerakan apa pun (library
   hanya mengantre hasil bila ada QR terdeteksi di frame).
6. Satu QR yang ditahan di depan kamera tidak memicu buka/tolak
   berulang-ulang (cooldown 3 detik sesudah ditolak, 8 detik sesudah dibuka).

Opsional: ubah `USE_TELEGRAM` menjadi `1` di sketch untuk mengirim pesan
`Gerbang dibuka: <kode>` ke Telegram setiap ada QR valid (butuh WiFi +
bot Telegram; isi `WIFI_SSID`, `WIFI_PASS`, `BOT_TOKEN`, `CHAT_ID`).

## Wiring

| Komponen | Pin ESP32-CAM | Keterangan |
|---|---|---|
| Servo SG90 (palang) | GPIO13 (sinyal), 5V, GND | PWM LEDC 50 Hz, timer 1 / channel 2 |
| Buzzer aktif | GPIO12 (+), GND (−) | HIGH = bunyi |
| LED merah (ditolak) | GPIO2 (anoda), GND | Seri resistor 220 ohm |
| LED hijau (diterima) | GPIO4 (anoda), GND | Seri resistor 220 ohm |
| LCD 16x2 I2C | SDA GPIO15, SCL GPIO14, 5V, GND | Alamat I2C 0x27 (coba 0x3F bila kosong) |
| Kamera OV2640 | pin tetap board AI Thinker | Jangan diubah |
| Catu | 5V 2A ke rel 5V + GND | Servo + LCD + ESP32-CAM dari rel ini |

Skema lengkap: [schematic.png](schematic.png)

Catatan pin: GPIO15 adalah pin strapping (MTDO). Backpack LCD punya pull-up
ke VCC sehingga SDA tertahan HIGH saat boot; bila board gagal boot, lepas
dulu konektor LCD, nyalakan board, lalu pasang lagi — atau pindah SDA ke
pin bebas lain dan sesuaikan `PIN_LCD_SDA` di sketch.

## Konfigurasi (di sketch)

- `PREFIX_QR "PARKIR-"` — QR valid harus diawali teks ini.
- `SUDUT_BUKA 90`, `WAKTU_BUKA_MS 5000` — palang terbuka 90 derajat
  selama 5 detik.
- `BEEP_SINGKAT_MS 150`, `BEEP_PANJANG_MS 1000`.
- `USE_TELEGRAM 0` — tanpa Telegram secara default.

Servo digerakkan PWM LEDC 50 Hz langsung via API LEDC ESP-IDF (timer 1,
channel 2, low-speed mode) — sengaja tidak pakai library ESP32Servo,
karena library itu mengambil channel LEDC bebas dan bisa merebut channel 0
(high-speed) yang dipakai kamera untuk clock XCLK. API lama
`ledcSetup`/`ledcAttachPin` juga sudah dihapus di ESP32 core 4.x.

## Compile terverifikasi

- arduino-cli 1.6.0, ESP32 core 4.0.0, FQBN `esp32:esp32:esp32cam`
- Sketch memakai 424.171 byte (13%) program storage, maksimum 3.145.728 byte
- Variabel global memakai 36.724 byte (11%) dynamic memory, maksimum 327.680 byte
- Terverifikasi 7 Desember 2026

## Library

Folder `libraries/` berisi ZIP library yang dipakai sketch (salin ke folder
`libraries` Arduino IDE):

- `ESP32QRCodeReader.zip` — ESP32QRCodeReader 1.1.0, clone dari
  https://github.com/alvarowolfx/ESP32QRCodeReader (tidak ada di Library
  Manager). Patch lokal 7 Des 2026 supaya compile di ESP32 core 4.0.0:
  header `ESP32QRCodeReader.h` + `ESP32CameraPins.h` disalin dari `include/`
  ke `src/` (Arduino CLI tidak mencari di `include/`), deklarasi maju
  `ps_malloc` di `quirc/decode.c` + `openmv/collections.c`, dan
  `#include <string.h>` di `collections.c` (GCC baru menolak implicit
  declaration).
- `LiquidCrystal_I2C.zip` — LiquidCrystal_I2C 1.1.2.
- Bila `USE_TELEGRAM 1`: UniversalTelegramBot 1.3.0 + ArduinoJson 6.21.5
  (tersedia di Library Manager, jangan pakai ArduinoJson v7).

## Lisensi

MIT — lihat [LICENSE](LICENSE).
