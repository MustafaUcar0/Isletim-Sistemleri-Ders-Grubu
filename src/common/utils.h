/**
 * @file utils.h
 * @brief Zamanlama ve iş parçacığı güvenli loglama fonksiyonları.
 *
 * Ödev yönergesi Bölüm 2.b'deki zorunlu olayların (üretim, tüketim, kilit
 * alma/bırakma, kilitlenme) tek bir ortak biçimle loglanmasını sağlar.
 */

#ifndef UTILS_H
#define UTILS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* ---- Loglama yaşam döngüsü ---- */

/**
 * @brief Loglama alt sistemini ve başlangıç saatini ilklendirir.
 *
 * @param log_filepath Logların ayrıca yazılacağı dosya (NULL ise yalnızca ekran).
 * @return 0 başarılıysa, -1 dosya açılamazsa.
 */
int logger_init(const char *log_filepath);

/**
 * @brief Sessiz mod: üretim/tüketim/kilit olayları ekrana değil yalnızca dosyaya yazılır.
 *
 * Kilitlenme, bloke uyarısı, bilgi ve hata satırları her durumda ekranda görünür.
 */
void logger_set_quiet(bool quiet);

/**
 * @brief Açık log dosyasını döndürür (performans raporunu eklemek için; yoksa NULL).
 */
FILE *logger_get_file(void);

/**
 * @brief Log dosyasını kapatır.
 */
void logger_close(void);

/* ---- Olay loglama fonksiyonları ---- */

/** @brief Bir öğenin üretilip tampona eklendiğini loglar. */
void log_produce(const char *thread_id, const char *buffer_name, int item_value, int current_count, int capacity);

/** @brief Bir öğenin tampondan alınıp tüketildiğini loglar. */
void log_consume(const char *thread_id, const char *buffer_name, int item_value, int current_count, int capacity);

/** @brief Kilidin alındığını loglar (örn. "İş parçacığı P1, A_mutex kilidini aldı"). */
void log_lock_acquire(const char *thread_id, const char *resource_name);

/** @brief Kilidin bırakıldığını loglar. */
void log_lock_release(const char *thread_id, const char *resource_name);

/** @brief Bir iş parçacığının beklemeye geçtiğini nedeniyle birlikte loglar. */
void log_wait(const char *thread_id, const char *resource_name, const char *reason);

/** @brief Uzun süredir bloke olan bir iş parçacığını loglar. */
void log_blocked(const char *fmt, ...);

/** @brief Kilitlenme (deadlock) ile ilgili bir satır loglar. */
void log_deadlock(const char *fmt, ...);

/** @brief Genel bilgi mesajı loglar. */
void log_info(const char *fmt, ...);

/** @brief Hata mesajı loglar. */
void log_error(const char *fmt, ...);

/* ---- Zamanlama yardımcıları ---- */

/** @brief Monotonik sistem saatini milisaniye cinsinden döndürür. */
double get_monotonic_ms(void);

/** @brief logger_init() çağrısından bu yana geçen süreyi (ms) döndürür. */
double get_elapsed_ms(void);

/** @brief Çağıran iş parçacığını verilen milisaniye kadar uyutur. */
void sleep_ms(int milliseconds);

#endif /* UTILS_H */
