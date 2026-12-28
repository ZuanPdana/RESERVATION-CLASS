# Pintu reservasi kelas · ESP32-S3

Firmware untuk keypad I²C, sensor pintu magnetik digital dan satu relay solenoid DC. ESP32-S3 membaca posisi pintu melalui GPIO 4. GPIO 5 memberi pulsa ke modul relay setelah Laravel menyetujui akses keypad atau pengelola mengirim perintah buka yang sah.

## Siapkan Config.h

Untuk instalasi baru, salin [src/Config.h.example](src/Config.h.example) ke `src/Config.h`. Jalankan dari folder yang berisi `platformio.ini` di PowerShell. Perintah ini mempertahankan konfigurasi yang sudah ada.

```powershell
if (-not (Test-Path -LiteralPath .\src\Config.h)) {
    Copy-Item -LiteralPath .\src\Config.h.example -Destination .\src\Config.h
}
```

Edit hanya `src/Config.h` untuk perangkat Anda. Simpan kata sandi di komputer lokal. Contoh memakai `BENCH_TEST = true` agar jaringan mati selama uji meja. Tombol keluar tetap aktif. Lepaskan solenoid sebelum menguji.

Ikuti [panduan pairing](#pairing) setelah memeriksa sambungan dan menguji sensor.

## Tombol keluar dan LCD 16×2

Hubungkan tombol tekan sesaat NO di sisi dalam antara GPIO 7 dan GND. Pull-up internal aktif. Tombol yang tertahan saat boot harus dilepas sebelum digunakan. Tombol lokal dan perintah MQTT `unlock` yang sah memberi pulsa 2 detik tanpa menunggu Hall, termasuk saat pintu terbuka. Selama jeda 5 detik sejak awal pulsa, tekanan baru diabaikan. Tombol bekerja tanpa internet dan tetap aktif dalam BENCH_TEST. Sediakan pembuka mekanis independen untuk keadaan darurat.

LCD LiquidCrystal_I2C memakai alamat 0x27, keypad 0x21. Keduanya berbagi GPIO 8 (SDA) dan GPIO 9 (SCL). Untuk backpack LCD dengan pull-up 5 V, gunakan level shifter I²C dua arah dengan sisi LV 3,3 V di ESP32 dan keypad, sisi HV 5 V di LCD dan GND bersama. Jangan hubungkan sinyal 5 V langsung ke ESP32. Sesuaikan LCD_ADDRESS di src/Config.h bila alamat berbeda, misalnya 0x3F.

Uji tanpa solenoid. Pantau Serial 115200 saat boot. Pastikan LCD menampilkan status, kode disamarkan, dan tombol yang ditahan hanya menghasilkan satu pulsa, termasuk saat Wi-Fi mati. Jika LCD tidak terdeteksi, periksa alamat dan kabel lalu restart. Pembaruan LCD dapat tertunda selama koneksi jaringan.

## Integrasi lokal dengan reservasi_kelas

Perangkat A304 memakai revisi pasangan 2. Laravel lokal sudah mengirim jadwal dan memisahkan ID publisher serta subscriber. Lewati kedua patch lama di bawah. Jalankan `php artisan mqtt:subscribe` dan `php artisan schedule:work` di terminal terpisah dari root Laravel.

1. Uji dengan solenoid dilepas. Pastikan Hall melaporkan posisi yang benar dan pulsa buka berakhir otomatis.
2. Untuk pengujian terisolasi, tambahkan A304 ke daftar `DOOR_LOCK_SUPPORTED_DEVICE_IDS` di .env Laravel. Jika belum ada, gunakan `DOOR_LOCK_SUPPORTED_DEVICE_IDS=A304`. Jalankan `php artisan config:clear` dan mulai ulang proses Laravel yang persisten.
3. Saat pintu tertutup stabil, kirim Kunci dari web. Periksa log `LOCK: relay OFF`, ACK `executed` dan pembaruan sensor. Saat pintu terbuka atau sensor belum stabil, firmware menolak perintah. ACK hanya mengonfirmasi penulisan GPIO, posisi baut tetap tidak diketahui.
4. Aktifkan fitur di produksi setelah pengujian berhasil. Web lokal mengirim jadwal alarm tanpa `active_id` dan belum menerbitkan `finish_reservation`.

## Penyelesaian reservasi

Perintah `finish_reservation` memerlukan backend Laravel yang kompatibel dari paket Reservasi-Selesai, termasuk jadwal dengan `active_id` dan subscriber yang mengirim perintah serta menerima ACK. Firmware saja tidak menambahkan fitur tersebut ke web.

Saat perintah diterima dan tidak ada reservasi aktif, buzzer berbunyi bergantian selama pintu terbuka. Setelah Hall membaca pintu tertutup secara stabil, output relay dimatikan, buzzer berbunyi konfirmasi, dan ACK dikirim ke Laravel. Relay OFF dan posisi pintu tertutup tidak membuktikan baut terkunci; sediakan mekanisme keluar manual dan uji tanpa solenoid terlebih dahulu.

Perintah dan jadwal harus diterbitkan backend dengan QoS 1 tanpa retain; konfigurasi broker harus melarang pesan retained pada topik perintah karena callback pustaka MQTT tidak menyampaikan flag retain. ACK menggunakan QoS 1 tanpa retain dan dikirim ulang setelah permintaan yang sama diterima lagi atau koneksi kembali jika ACK belum berhasil dikirim. Riwayat perintah dan alarm hanya disimpan di RAM, sehingga tidak bertahan setelah reboot. Pembukaan darurat harus memakai mekanisme mekanis yang tidak bergantung pada ESP32.

MQTT dan koneksi TLS masih berjalan secara sinkron; keypad dapat terlambat merespons selama percobaan koneksi atau menunggu PUBACK. Timer relay dan buzzer berjalan terpisah dari operasi jaringan.

## Alarm akhir reservasi

Hubungkan modul buzzer aktif dengan masukan 3,3 V ke GPIO 6 dan GND kontrol. Sesuaikan `BUZZER_ACTIVE_LEVEL` di `src/Config.h`; gunakan driver jika buzzer tidak memiliki modul yang sesuai.

Saat sesi berakhir, buzzer menyala 10 detik. Jika pintu terbuka saat sesi berakhir dan tetap terbuka, setelah 10 menit buzzer berbunyi satu detik dan diam satu detik berulang hingga pintu tertutup. Jadwal sesi baru juga menghentikan pengingat berulang.

Firmware memerlukan jadwal dari Laravel. Tinjau `laravel/alarm.patch` terhadap proyek Laravel Anda, jalankan `git apply --check` sebelum menerapkannya, dan mulai ulang subscriber. Izinkan backend publish dan perangkat subscribe ke `rooms/v1/devices/<DEVICE_ID>/schedule`, QoS 1 tanpa retain. Pastikan waktu server dan ESP32 sinkron serta `PAIRING_REVISION` sesuai pasangan aktif.

Untuk tes tanpa broker, lepaskan solenoid, aktifkan `BENCH_TEST`, pastikan sensor membaca pintu terbuka, lalu kirim `B` melalui Serial Monitor. `OPEN_LIMIT_MS` dapat diperkecil sementara untuk pengujian; kembalikan ke 600000 dan nonaktifkan `BENCH_TEST` setelahnya.

Jadwal yang sudah diterima tetap berjalan saat jaringan terputus, tetapi perubahan offline baru diketahui setelah sinkronisasi; pengingat tidak dipulihkan setelah reboot. Perubahan Laravel dan pengujian perangkat fisik tetap diperlukan.

**Uji pertama dengan kabel solenoid dilepas dari kontak relay.** Pasang beban hanya setelah memastikan tegangan, polaritas, posisi magnet, durasi pulsa dan perilaku ketika board menyala ulang. Siapkan mekanisme keluar manual dari dalam yang bisa digunakan saat listrik, perangkat atau jaringan gagal.

## 1. Tentukan sambungan

Nomor di tabel adalah nomor GPIO. Periksa label pin pada varian board Anda. Gunakan level logika 3,3 V untuk semua sambungan ke ESP32-S3.

| Perangkat | Pin perangkat | Ke ESP32-S3 |
| --- | --- | --- |
| Sensor Hall digital | DO / OUT | GPIO 4 |
| Sensor Hall digital | GND | GND |
| Sensor Hall digital | VCC | 3V3 hanya jika modul mendukungnya |
| Modul relay dengan masukan 3,3 V | IN | GPIO 5 |
| Modul relay nonisolasi | GND | GND bersama pada sisi kontrol |
| Modul relay | VCC / JD-VCC | Catu sesuai spesifikasi modul dan skema isolasinya |
| PCF8574 | SDA | GPIO 8 |
| PCF8574 | SCL | GPIO 9 |
| PCF8574 | VCC, GND | 3V3, GND dengan pull-up I²C ke 3,3 V |

### Sensor di kusen, magnet di daun pintu

Pasang keduanya sejajar saat tertutup. Gunakan keluaran **digital**. Untuk sensor Hall tiga kabel, periksa lembar data untuk fungsi tiap kabel, tegangan catu dan tipe keluaran. Pada keluaran open-collector gunakan pull-up ke 3,3 V jika diizinkan lembar data. Gunakan penyesuai level atau isolasi jika sinyal mencapai 5 V atau 12 V. Hindari keluaran analog AO.

Untuk sakelar magnetik **dua kabel berupa kontak kering** yang tersambung saat magnet dekat, hubungkan satu kabel ke GPIO 4 dan satu ke GND. Gunakan pengaturan bawaan LOW. Sensor elektronik dua kabel bertegangan memerlukan antarmuka yang sesuai.

Saat bawaan LOW, firmware mengaktifkan pull-up internal. Magnet dekat menarik input ke GND dan berarti tertutup. Kabel putus juga dapat terbaca sebagai pintu terbuka. Untuk sensor digital yang secara aktif menghasilkan HIGH saat tertutup, atur `HALL_CLOSED_LEVEL = HIGH`. Ini mengaktifkan pull-down. Bila kontak kering justru tersambung saat magnet jauh, pilih pasangan terminal yang tersambung hanya ketika magnet dekat atau gunakan antarmuka pembalik yang sesuai. Verifikasi kedua posisi di Serial sebelum memasang beban.

### Relay dan solenoid

Contoh menggunakan kunci DC satu kumparan yang **membuka saat diberi daya** dan kembali mengunci secara mekanis setelah daya diputus. Pastikan tipe dan batas waktu aktif dari pabrikan cocok. Kunci magnetik yang harus terus diberi daya, kunci dua kumparan, serta kunci pembalik polaritas memerlukan rangkaian dan logika berbeda.

| Jalur sisi beban | Sambungan |
| --- | --- |
| Positif catu DC khusus solenoid | Sekring sesuai beban, lalu terminal COM relay |
| Terminal NO relay | Positif solenoid |
| Negatif solenoid | Negatif catu DC solenoid |
| Dioda flyback bila belum ada proteksi internal dan sesuai spesifikasi pabrikan | Paralel pada solenoid DC, katoda bergaris ke positif solenoid dan anoda ke negatif |

Gunakan kontak relay dengan rating DC yang sesuai arus beban induktif dan catu sesuai spesifikasi solenoid. Jangan mengalirkan arus solenoid atau kumparan relay langsung dari GPIO. Pastikan modul relay tidak mengumpankan 5 V ke IN. Pakai driver atau isolator yang sesuai bila diperlukan. Beri bias perangkat keras agar relay tetap OFF saat reset dan sebelum firmware berjalan, misalnya pull-up ke 3,3 V untuk IN aktif LOW yang kompatibel. Uji juga dengan daya ESP32 diputus.

Jika memakai kunci geser yang tidak boleh menonjol saat daun pintu terbuka, hentikan pemasangan dan cocokkan dengan pengendali kunci khusus. Firmware memutus daya saat pintu terdeteksi terbuka. Kunci harus bisa menutup secara mekanis dalam kondisi itu. Solenoid melepaskan pengunci, sedangkan daun pintu masih perlu digerakkan tangan atau penutup pintu mekanis. Hall hanya menunjukkan posisi relatif magnet. Untuk memastikan baut terkunci, gunakan sensor posisi baut terpisah.

## 2. Buka proyek dan uji di meja

**PlatformIO** — buka direktori proyek yang memuat `platformio.ini`. Profil `esp32-s3-devkitc-1` memakai flash QIO 16 MB dan PSRAM OPI. Pastikan konfigurasi ini sesuai modul Anda sebelum upload. Gunakan Build, Upload dan Monitor. Konfigurasi memakai port serial UART 115200 baud. Jika hanya terhubung lewat USB native, gunakan pengaturan USB CDC On Boot yang sesuai board.

PlatformIO memasang pustaka PCF8574, LiquidCrystal_I2C, MQTT dan ArduinoJson sesuai `platformio.ini`.

Semua pengaturan pengguna ada di **`src/Config.h`**.

1. Dengan kabel solenoid dilepas, atur `BENCH_TEST = true` sebelum unggah pertama agar jaringan tetap mati meskipun kredensial sudah terisi. Unggah dan buka Serial Monitor 115200. Periksa bahwa relay benar-benar OFF saat boot dan reset. Jika relay menyala saat tertulis OFF di Serial, putus catu lalu periksa `RELAY_ACTIVE_LEVEL`. Ubah menjadi HIGH untuk relay aktif HIGH.
2. Dekatkan magnet. Pastikan muncul `Hall: PINTU TERTUTUP`. Jauhkan magnet dan periksa `Hall: PINTU TERBUKA`. Pembacaan disaring selama 60 ms. Ulangi beberapa kali. Pastikan posisi magnet dan polaritas benar.
3. Untuk uji relay tanpa solenoid, simulasikan pintu tertutup, tunggu pembacaan stabil, lalu kirim satu huruf besar `U` dari Serial Monitor. Pastikan LED relay menyala lalu padam setelah sekitar 2 detik. Tunggu 5 detik dari awal pulsa sebelum mengulang.
4. Ulangi uji dan jauhkan magnet saat pulsa masih aktif. Relay harus padam ketika posisi terbuka stabil. Saat pintu terbuka, pengiriman `U` harus ditolak. Uji juga kontak NO dengan multimeter saat sisi beban tanpa catu.
5. **Kembalikan `BENCH_TEST = false` dan unggah ulang sebelum dipakai di pintu.** Perintah Serial untuk membuka kunci hanya tersedia dalam mode uji. Dengan kredensial contoh dan mode uji mati, Hall dan keypad masih terbaca secara lokal, akses web dinonaktifkan dan tombol keluar tetap aktif.

Pulsa bawaan `UNLOCK_MS = 2000`. Waktu minimum antara awal dua pulsa `COOLDOWN_MS = 5000`. Sesuaikan keduanya dengan batas kerja kumparan. Timer membaca Hall dan mengendalikan batas pulsa tiap 10 ms secara terpisah dari MQTT. Gunakan pembatas waktu perangkat keras bila beban harus terlindung dari perangkat lunak yang berhenti atau kontak relay yang gagal.

<a id="pairing"></a>

## 3. Pairing ESP32 dengan ruangan di Laravel

1. Masuk sebagai Admin, buka **Perangkat**, lalu pilih perangkat aktif. Jika perangkat belum terdaftar, tambahkan dan simpan kredensial perangkat yang diberikan web.
2. Periksa **Pasangan**. Jika ruangannya sudah benar, langsung lanjut ke langkah 4. Untuk memasangkan perangkat baru, buka **Pasangan ruangan**, pilih **Pasangkan ke ruangan**, pilih ruangan tujuan, lalu klik **Pasangkan**.
3. Jika memindahkan perangkat, gunakan **Pindahkan ke ruangan**. Periksa perangkat dan ruangan yang akan diganti sebelum memilih **Konfirmasi Pemindahan**. Pergantian pasangan membatalkan perintah yang tertunda.
4. Di **Riwayat pasangan**, cari baris ruangan aktif yang belum memiliki tanggal **Dilepas**. Salin angka **Revisi** dari baris itu. Cek ulang setiap kali memasangkan ulang atau memindahkan perangkat.
5. Isi pengaturan berikut di `src/Config.h`. Nilai A304 dan revisi 2 hanya contoh. Gunakan ID perangkat persis seperti di web, termasuk huruf besar dan kecil.

| Pengaturan | Nilai yang diisi |
|---|---|
| `DEVICE_ID` | `"A304"`, tanpa awalan `device-` |
| `PAIRING_REVISION` | `2`, angka tanpa tanda kutip dari riwayat aktif |
| `WIFI_SSID`, `WIFI_PASSWORD` | Nama dan kata sandi Wi-Fi perangkat |
| `MQTT_HOST`, `MQTT_PORT` | Host deployment EMQX tanpa skema dan port TLS, biasanya `8883` |
| `MQTT_PASSWORD` | Kata sandi akun perangkat `device-A304` di EMQX |
| `BENCH_TEST` | `false` setelah uji meja selesai |

6. Cocokkan akun dan izin MQTT di bawah. Jalankan subscriber dan scheduler Laravel, lalu **Build → Upload → Monitor** di PlatformIO dengan baud 115200. Ulangi unggah setiap kali mengubah konfigurasi.
7. Pastikan Serial menampilkan `MQTT siap` dan web menampilkan **Terhubung**. Gerakkan magnet dan periksa perubahan posisi pintu di ruangan yang dipilih. Dengan solenoid masih dilepas, uji **Buka Kunci** dan periksa ACK. Jika status online tetapi perintah ditolak, cocokkan revisi dan waktu perangkat. Jika log Laravel menunjukkan `Unauthorized`, cek akun backend di EMQX sebelum mencoba lagi.

### Akun dan izin MQTT

1. Gunakan deployment EMQX privat dengan TLS. Atur `EMQX_TRANSPORT=php` di Laravel. Pastikan host, port, TLS dan akun backend pada halaman pengaturan EMQX sudah benar. Pengaturan tersimpan dari web dapat mengesampingkan nilai lingkungan.
2. Di EMQX, buat akun terpisah untuk setiap perangkat. Username sekaligus client ID firmware dibuat dengan awalan `device-`, misalnya `device-A304`. Password harus cocok dengan akun di broker. Akun Laravel harus berbeda dari akun ESP32. Broker publik `broker.emqx.io` diblokir firmware.
3. Ganti A304 dengan ID perangkat Anda. Pastikan CA di `src/RootCA.h` sesuai dan NTP dapat diakses. Terapkan izin per akun sesuai tabel. Gunakan QoS 1, tanpa retain. Tolak akses lainnya, terutama publish perangkat ke topik perintah atau keputusan. Hindari konfigurasi umum yang mengizinkan semua akun ke semua topik.

| Topik contoh | ESP32-S3 | Laravel |
| --- | --- | --- |
| `rooms/v1/devices/A304/presence` | Publish | Subscribe |
| `rooms/v1/devices/A304/access/request` | Publish | Subscribe |
| `rooms/v1/devices/A304/access/result` | Subscribe | Publish |
| `rooms/v1/devices/A304/event` | Publish | Subscribe |
| `rooms/v1/devices/A304/command` | Subscribe | Publish |
| `rooms/v1/devices/A304/schedule` | Subscribe | Publish |
| `rooms/v1/devices/A304/ack` | Publish | Subscribe |

Akun backend memerlukan filter langganan dengan `+` pada posisi ID perangkat untuk empat topik Subscribe. Batasi ESP32 hanya ke ID miliknya. Jalankan `php artisan config:clear` setelah memperbarui konfigurasi Laravel. Jalankan aplikasi web, lalu di dua terminal terpisah dari root Laravel, jalankan `php artisan mqtt:subscribe` dan `php artisan schedule:work`. Hindari menjalankan dua subscriber dengan ID klien sama.

### Perbaikan opsional untuk tombol Buka Kunci

Kode `PhpMqttTransport.php` pada arsip web yang diperiksa memakai ID klien yang sama untuk permintaan HTTP dan subscriber. Ini dapat memutus subscriber ketika pengelola mengirim perintah. Jika implementasi Anda masih sama, gunakan `laravel-opsional/subscriber.patch`. Perubahan hanya memisahkan ID klien publish HTTP menjadi `web-` diikuti 16 karakter heksadesimal acak. Subscriber tetap memakai ID yang dikonfigurasi. Jika ACL mensyaratkan pola client ID, pastikan akun backend boleh memakai ID publisher baru.

Salin `subscriber.patch` ke root proyek Laravel, tinjau perubahannya, lalu jalankan perintah berikut dengan Git. Jika pemeriksaan gagal, hentikan dan bandingkan file pada proyek Anda. Perubahan ini opsional, tidak diperlukan untuk membaca Hall secara lokal.

```sh
git apply --check subscriber.patch
git apply subscriber.patch
```

Mulai ulang proses subscriber dan proses PHP persisten setelah menerapkan perubahan. Untuk membatalkan patch yang belum dimodifikasi gunakan `git apply -R subscriber.patch`. Tidak ada perubahan migrasi atau tampilan web.

## 4. Verifikasi akses dan posisi

Keypad tetap menggunakan PCF8574 alamat `0x21`, SDA 8 dan SCL 9 pada 100 kHz. P0 sampai P3 adalah baris dan P4 sampai P7 adalah kolom.

| Baris | P4 | P5 | P6 | P7 |
| --- | --- | --- | --- | --- |
| P0 | D | # | 0 | * |
| P1 | C | 9 | 8 | 7 |
| P2 | B | 6 | 5 | 4 |
| P3 | A | 3 | 2 | 1 |

- Tekan `#` tanpa angka untuk mode Enter atau enam digit lalu `#` untuk mode kode. `*` menghapus satu angka, `A` mengosongkan input. PIN tidak dicetak. Ketentuan reservasi dan izin akses mengikuti Laravel.
- Akses keypad memerlukan pintu tertutup stabil dan respons `allow` untuk ID permintaan yang cocok dalam 5 detik. Uji juga tombol keluar dan perintah pengelola `unlock` saat Hall terbuka. Keduanya tetap harus memberi pulsa setelah jeda selesai. Perintah `lock` tetap memerlukan pintu tertutup stabil.
- Untuk tombol Buka Kunci di web, tunggu perangkat online dan NTP tersinkron. Perintah pengelola memakai UUID, masa berlaku maksimal 5 detik dan pemeriksaan urutan. ACK `executed` berarti pulsa relay sudah diperintahkan. Periksa kejadian Hall untuk mengetahui apakah pintu benar-benar dibuka.
- Status Hall dikirim pada koneksi awal, setiap perubahan stabil, setelah tersambung kembali dan setiap 120 detik. Contoh isi topik `event` berikut memakai UTC. Saat perangkat offline, web menerima kondisi terkini setelah tersambung kembali. Riwayat lengkap saat offline tidak disimpan.
- Firmware mengirim heartbeat tiap 30 detik. Saat koneksi hilang, permintaan akses yang belum selesai dibatalkan. Logika insiden pintu terbuka mengikuti `DeviceTelemetry` di Laravel.

```json
{"event_id":"67d8b19287ab401094acabf152afa1c8","event_type":"sensor_change","sensor_change":"open","observed_at":"2026-12-25T09:00:00.123Z"}
```

| Gejala | Yang perlu diperiksa |
| --- | --- |
| Hall selalu terbuka | Jarak dan kutub magnet, DO, GND, level logika dan pull-up |
| PCF8574 tidak terdeteksi | Alamat 0x21, GPIO 8/9, urutan kabel, suplai dan pull-up |
| Web online tetapi posisi tidak berubah | ACL topik event, subscriber, perangkat aktif, pasangan ruang dan jam server |
| Perintah ditolak | Revisi pasangan, NTP, status Hall, batas 5 detik dan jeda relay |
| Relay aktif tanpa perintah | Segera putus catu beban. Periksa polaritas, bias saat reset dan rangkaian driver |
| Relay berbunyi tetapi pintu tidak bisa dibuka | Periksa tegangan beban, COM/NO, arus catu, tipe kunci dan mekanisme pengunci |

## 5. Pengujian paket

Uji build, perangkat fisik, dan koneksi ke deployment EMQX Anda masih diperlukan. Patch Laravel bersifat opsional dan harus diperiksa terhadap proyek Laravel Anda sebelum diterapkan.

Referensi teknis tersedia pada [panduan Espressif ESP32-S3-DevKitC-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp-dev-kits-en-master-esp32s3.pdf), [PCF8574](https://github.com/RobTillaart/PCF8574), [MQTT](https://github.com/256dpi/arduino-mqtt) dan [otorisasi EMQX](https://docs.emqx.com/en/emqx/latest/access-control/authz/authz.html).
