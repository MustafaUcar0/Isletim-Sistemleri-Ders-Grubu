/**
 * @file metrics.c
 * @brief Performans ölçümü ve Türkçe raporlama gerçeklemesi.
 */

#include "metrics.h"
#include "common/utils.h"

#include <string.h>

#ifndef _WIN32
#include <sys/resource.h>
#endif

/** @brief Sürecin toplam (kullanıcı + çekirdek) CPU süresini ms olarak döndürür. */
static double get_process_cpu_ms(void) {
#ifdef _WIN32
    FILETIME create_t, exit_t, kernel_t, user_t;
    if (GetProcessTimes(GetCurrentProcess(), &create_t, &exit_t, &kernel_t, &user_t)) {
        ULARGE_INTEGER k, u;
        k.LowPart = kernel_t.dwLowDateTime;
        k.HighPart = kernel_t.dwHighDateTime;
        u.LowPart = user_t.dwLowDateTime;
        u.HighPart = user_t.dwHighDateTime;
        return (double)(k.QuadPart + u.QuadPart) / 10000.0; /* 100 ns birimi -> ms */
    }
#else
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        return (double)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000.0
             + (double)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000.0;
    }
#endif
    return 0.0;
}

void metrics_init(SystemMetrics *metrics, const SystemConfig *config) {
    memset(metrics, 0, sizeof(*metrics));
    metrics->thread_count = config->thread_count;
    for (int i = 0; i < config->thread_count; i++) {
        memcpy(metrics->per_thread[i].thread_id, config->threads[i].id, MAX_NAME_LEN);
    }
}

void metrics_start(CpuTimer *timer) {
    timer->wall_start_ms = get_monotonic_ms();
    timer->cpu_start_ms = get_process_cpu_ms();
}

void metrics_stop(SystemMetrics *metrics, const CpuTimer *timer) {
    double wall_ms = get_monotonic_ms() - timer->wall_start_ms;
    double cpu_ms = get_process_cpu_ms() - timer->cpu_start_ms;
    if (wall_ms < 1.0) {
        wall_ms = 1.0; /* Sıfıra bölmeyi önle */
    }
    metrics->elapsed_sec = wall_ms / 1000.0;
    metrics->cpu_usage_percent = cpu_ms / wall_ms * 100.0;
}

void metrics_collect(SystemMetrics *metrics, const BoundedBuffer *buffers, int buffer_count) {
    metrics->total_produced = 0;
    metrics->total_consumed = 0;
    for (int i = 0; i < metrics->thread_count; i++) {
        metrics->total_produced += metrics->per_thread[i].items_produced;
        metrics->total_consumed += metrics->per_thread[i].items_consumed;
    }
    for (int b = 0; b < buffer_count; b++) {
        metrics->remaining[b] = buffers[b].count;
        metrics->buffer_in[b] = buffers[b].total_in;
        metrics->buffer_out[b] = buffers[b].total_out;
    }
}

/** @brief Payda sıfırsa 0 döndüren bölme. */
static double safe_div(double value, double divisor) {
    return (divisor > 0.0) ? (value / divisor) : 0.0;
}

bool metrics_write_report(FILE *out, const SystemMetrics *m,
                          const SystemConfig *cfg, const DeadlockDetector *dd) {
    const char *line = "================================================================================\n";
    double sum_wait = 0.0;
    double sum_slot = 0.0;
    double sum_mutex = 0.0;
    uint64_t operations = 0;
    for (int i = 0; i < m->thread_count; i++) {
        sum_wait += m->per_thread[i].total_wait_ms;
        sum_slot += m->per_thread[i].slot_blocked_ms;
        sum_mutex += m->per_thread[i].mutex_blocked_ms;
        operations += m->per_thread[i].wait_count;
    }
    double sum_blocked = sum_slot + sum_mutex;
    /* Bütün iş parçacıklarının toplam ömrüne göre bloke geçen oran */
    double blocked_ratio = safe_div(sum_blocked, m->elapsed_sec * 1000.0 * m->thread_count) * 100.0;

    fprintf(out, "\n%s                         PERFORMANS ANALİZİ RAPORU\n%s", line, line);
    fprintf(out, "Çalışma süresi             : %.2f sn\n", m->elapsed_sec);
    fprintf(out, "Toplam üretilen öğe        : %llu\n", (unsigned long long)m->total_produced);
    fprintf(out, "Toplam tüketilen öğe       : %llu\n", (unsigned long long)m->total_consumed);
    fprintf(out, "Üretim verimi              : %.2f öğe/sn\n", safe_div((double)m->total_produced, m->elapsed_sec));
    fprintf(out, "Tüketim verimi             : %.2f öğe/sn\n", safe_div((double)m->total_consumed, m->elapsed_sec));
    fprintf(out, "Ortalama bekleme süresi    : %.3f ms/işlem\n", safe_div(sum_wait, (double)operations));
    fprintf(out, "Toplam bloke olma süresi   : %.2f ms (tampon: %.2f ms, mutex: %.2f ms)\n",
            sum_blocked, sum_slot, sum_mutex);
    fprintf(out, "Bloke geçen süre oranı     : %%%.2f\n", blocked_ratio);
    fprintf(out, "CPU kullanımı              : %%%.2f (tek çekirdeğe göre)\n", m->cpu_usage_percent);
    fprintf(out, "Kilitlenme sayısı          : %llu (sıklık: %.2f /dk)\n",
            (unsigned long long)dd->deadlock_count,
            safe_div((double)dd->deadlock_count, m->elapsed_sec / 60.0));
    if (dd->deadlock_count > 0) {
        fprintf(out, "Çözülen kilitlenme         : %llu\n", (unsigned long long)dd->recovered_count);
        fprintf(out, "Ortalama tespit gecikmesi  : %.2f ms\n",
                safe_div(dd->total_detect_latency_ms, (double)dd->deadlock_count));
    }

    fprintf(out, "\nKaynak çekişmesi ve veri bütünlüğü (tampon bazında):\n");
    bool consistent = true;
    for (int b = 0; b < cfg->buffer_count; b++) {
        bool ok = (m->buffer_in[b] == m->buffer_out[b] + (uint64_t)m->remaining[b]);
        consistent = consistent && ok;
        fprintf(out, "  %s[%d]: mutex çekişmesi %llu, dolu bekleme %llu, boş bekleme %llu\n",
                cfg->buffers[b].name, cfg->buffers[b].capacity,
                (unsigned long long)dd->mutex_contention[b],
                (unsigned long long)dd->full_waits[b],
                (unsigned long long)dd->empty_waits[b]);
        fprintf(out, "      eklenen %llu = alınan %llu + kalan %d -> %s\n",
                (unsigned long long)m->buffer_in[b], (unsigned long long)m->buffer_out[b],
                m->remaining[b], ok ? "TUTARLI" : "TUTARSIZ!");
    }

    fprintf(out, "\nİş parçacığı ayrıntıları (süreler ms):\n");
    /* Başlık elle hizalandı: printf genişliği Türkçe harfleri bayt olarak sayar */
    fprintf(out, "ID     | Üretilen | Tüketilen | Ort.bekleme | En uzun  | Tampon bloke | Mutex bloke | Geri çekilme\n");
    fprintf(out, "-------+----------+-----------+-------------+----------+--------------+-------------+-------------\n");
    for (int i = 0; i < m->thread_count; i++) {
        const ThreadMetrics *t = &m->per_thread[i];
        fprintf(out, "%-6s | %8llu | %9llu | %11.3f | %8.2f | %12.2f | %11.2f | %12llu\n",
                t->thread_id,
                (unsigned long long)t->items_produced,
                (unsigned long long)t->items_consumed,
                safe_div(t->total_wait_ms, (double)t->wait_count),
                t->max_wait_ms, t->slot_blocked_ms, t->mutex_blocked_ms,
                (unsigned long long)t->rollback_count);
    }
    fprintf(out, "%s", line);
    fflush(out);
    return consistent;
}
