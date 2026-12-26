# İşletim Sistemleri 2026–2027 Güz Dönem Projesi

Çoklu iş parçacıklı üretici–tüketici sistemi, senkronizasyon ve kilitlenme tespiti (C, pthread).

**Grup üyeleri:** Mustafa Uçar (G231210016) · Beyzanur Öztürk (G231210093) · Mürsel Bayram Saylan (G231210055)

## Derleme ve çalıştırma

```bash
make                                              # os_sim programını derler
./os_sim configs/sample.cfg                       # ödev yönergesindeki örnek
./os_sim configs/exp1_low_load.cfg cikti.txt      # logu ayrıca dosyaya yazar
make test                                         # testleri çalıştırır
make experiments                                  # 5 deneyi 60'ar sn çalıştırır (~5 dk)
```

Windows'ta (MinGW) `make` yerine `mingw32-make`, `./os_sim` yerine `.\os_sim.exe` kullanılır.

| Seçenek | Anlamı |
|---|---|
| `--duration <sn>` | Dosyadaki süre yerine bu süreyi kullanır (hızlı deneme için) |
| `--deadlock` | Zıt sırada kilitleme modunu açar (dosyada `deadlock:1` ile aynı) |
| `--no-recovery` | Kilitlenmeyi yalnızca tespit eder, çözmez (`recovery:0` ile aynı) |
| `--quiet` | Üretim/tüketim/kilit olaylarını ekrana değil yalnızca log dosyasına yazar |

## Yapılandırma dosyası

```text
A[22]        // A tamponunun boyutu
t:20         // çalışma süresi (sn)
P1>A         // P1, A'ya üretir
A>C1         // C1, A'dan tüketir
B>C3>A       // C3, B'den tüketip A'ya üretir
P1:2         // P1'in aralığı (ms)
deadlock:1   // isteğe bağlı: zıt sırada kilitleme (Deney 3)
recovery:0   // isteğe bağlı: kilitlenmeyi çözme (varsayılan 1)
```

Tamponlar bağlantılardan, bağlantılar sürelerden önce tanımlanmalıdır. En az 3 iş parçacığı gerekir.

## Dizin yapısı

```text
├── Makefile
├── README.md
├── configs/                  # örnek, 5 deney ve 3 ek kilitlenme senaryosu
├── src/
│   ├── main.c                # yaşam döngüsü: kur, başlat, bekle, kapat, raporla
│   ├── buffer.c / .h         # sınırlı tampon (mutex + semafor), bekleme ölçümü
│   ├── producer.c / .h       # üretici
│   ├── consumer.c / .h       # tüketici, tüketici-üretici, Deney 3 adımı
│   ├── deadlock.c / .h       # Bekleme Grafiği ile kilitlenme tespiti ve çözümü
│   ├── metrics.c / .h        # performans ölçümü ve rapor
│   └── common/
│       ├── types.h           # ortak veri yapıları
│       ├── config_parser.c/h # yapılandırma ayrıştırıcısı
│       ├── utils.c / .h      # loglama ve zamanlama
│       └── sync_compat.h     # Linux / Windows uyumluluk katmanı
├── tests/                    # ayrıştırıcı, tampon ve kilitlenme testleri
├── outputs/                  # deneylerin terminal çıktıları
└── docs/REPORT.pdf           # teknik rapor
```

## Log etiketleri

| Etiket | Olay |
|---|---|
| `ÜRETİM` / `TÜKETİM` | Öğe tampona eklendi / tampondan alındı |
| `SENKRON` | Kilit alındı / bırakıldı |
| `BEKLEME` | İş parçacığı beklemeye geçti (nedeniyle birlikte) |
| `BLOKE` | Bir iş parçacığı 1 saniyeden uzun süredir bloke |
| `DEADLOCK` | Kilitlenme: döngü, bloke iş parçacıkları, kaynak çekişmesi, çözüm |
