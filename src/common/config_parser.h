/**
 * @file config_parser.h
 * @brief Yapılandırma dosyası (.cfg) ayrıştırıcısı (Configuration Parser) arayüzü.
 *
 * Bu modül, ödev yönergesinde belirtilen formattaki
 * yapılandırma dosyalarını okuyup doğrular ve SystemConfig yapısına aktarır.
 */

#ifndef CONFIG_PARSER_H
#define CONFIG_PARSER_H

#include "types.h"

/**
 * @brief Verilen yoldaki yapılandırma dosyasını okur, ayrıştırır ve doğrular.
 *
 * Desteklenen sözdizimi:
 *  - Tampon tanımı       : A[22], B[12]
 *  - Çalışma süresi (sn) : t:20
 *  - Üretici bağlantısı  : P1>A
 *  - Tüketici bağlantısı : A>C1
 *  - Zincirleme tüketici : B>C3>A
 *  - İş parçacığı süresi : P1:2, C1:2 (milisaniye)
 *  - Yorumlar            : // ile başlayan satır veya satır sonu açıklamaları
 *  - İsteğe bağlı        : deadlock:1 (Deney 3 için zıt sırada kilitleme)
 *  - İsteğe bağlı        : recovery:0 (kilitlenmeyi yalnızca tespit et, çözme)
 *
 * @param filepath Yapılandırma dosyasının yolu.
 * @param config   Doldurulacak SystemConfig işaretçisi.
 * @return 0 başarılıysa; negatif hata kodu (ve stderr'e Türkçe açıklama) başarısızsa.
 */
int config_parse_file(const char *filepath, SystemConfig *config);

/**
 * @brief Tampon adına göre SystemConfig içindeki indisini bulur.
 *
 * @param config Sistem yapılandırması.
 * @param name   Aranan tampon adı (örn. "A").
 * @return Tampon indisi (>= 0) veya bulunamazsa INVALID_BUF_INDEX (-1).
 */
int config_find_buffer(const SystemConfig *config, const char *name);

/**
 * @brief İş parçacığı kimliğine göre SystemConfig içindeki indisini bulur.
 *
 * @param config Sistem yapılandırması.
 * @param id     Aranan iş parçacığı kimliği (örn. "P1", "C3").
 * @return İş parçacığı indisi (>= 0) veya bulunamazsa -1.
 */
int config_find_thread(const SystemConfig *config, const char *id);

/**
 * @brief Ayrıştırılan yapılandırmanın özetini standart çıktıya yazdırır.
 *
 * @param config Yazdırılacak sistem yapılandırması.
 */
void config_print_summary(const SystemConfig *config);

/**
 * @brief İş parçacığı rolünü okunabilir Türkçe metne çevirir.
 *
 * @param role İş parçacığı rolü.
 * @return Sabit Türkçe metin işaretçisi.
 */
const char *config_role_to_string(ThreadRole role);

#endif /* CONFIG_PARSER_H */
