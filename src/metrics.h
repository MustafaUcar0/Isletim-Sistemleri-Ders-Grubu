/**
 * @file metrics.h
 * @brief Performans ölçümü ve raporlama modülü arayüzü.
 *
 * Ödev yönergesi Bölüm 2.c'deki metrikler: verim, ortalama bekleme süresi,
 * CPU kullanımı, iş parçacığı bloke olma süresi ve kilitlenme sıklığı.
 */

#ifndef METRICS_H
#define METRICS_H

#include "buffer.h"
#include "deadlock.h"
#include "common/types.h"

#include <stdio.h>

/** @brief Ölçümün başlangıç anı. */
typedef struct {
    double wall_start_ms;   /* Gerçek zaman */
    double cpu_start_ms;    /* Sürecin o ana kadar harcadığı CPU süresi */
} CpuTimer;

/** @brief Ölçüm kayıtlarını sıfırlar ve iş parçacığı kimliklerini yazar. */
void metrics_init(SystemMetrics *metrics, const SystemConfig *config);

/** @brief Süre ve CPU ölçümünü başlatır. */
void metrics_start(CpuTimer *timer);

/** @brief Süre ve CPU ölçümünü bitirir (çalışma süresi dolduğu anda çağrılır). */
void metrics_stop(SystemMetrics *metrics, const CpuTimer *timer);

/** @brief Toplamları hesaplar. Bütün iş parçacıkları sonlandıktan sonra çağrılmalıdır. */
void metrics_collect(SystemMetrics *metrics, const BoundedBuffer *buffers, int buffer_count);

/**
 * @brief Raporu verilen akışa yazar.
 * @return true her tamponda "eklenen = alınan + kalan" eşitliği sağlanıyorsa.
 */
bool metrics_write_report(FILE *out, const SystemMetrics *metrics,
                          const SystemConfig *config, const DeadlockDetector *dd);

#endif /* METRICS_H */
