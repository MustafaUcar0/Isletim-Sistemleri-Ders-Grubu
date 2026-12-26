/**
 * @file producer.c
 * @brief Üretici (Producer) iş parçacığı gerçeklemesi.
 *
 * Yapılandırılan aralıkla bir tamsayı üretir ve paylaşılan tampona ekler.
 * Tampon doluysa buffer_push() içinde bekler.
 */

#include "producer.h"
#include "common/utils.h"

void *producer_thread_func(void *arg) {
    ProducerArgs *p = (ProducerArgs *)arg;
    if (p == NULL || p->config == NULL || p->output_buffer == NULL || p->running == NULL) {
        return NULL;
    }

    log_info("Üretici %s başlatıldı -> %s (aralık: %d ms)",
             p->ctx.id, p->output_buffer->name, p->config->interval_ms);

    int produced = 0;
    while (atomic_load(p->running)) {
        /* 1. Üretim süresini sleep ile simüle et */
        sleep_ms(p->config->interval_ms);
        /* Uyku sırasında sistem kapanmış olabilir; kapanıştan sonra yeni öğe üretme */
        if (!atomic_load(p->running)) {
            break;
        }

        /* 2. Artan bir tamsayı üret. Üreticinin indisi ITEM_ID_BASE ile çarpıldığı
         *    için değerin hangi üreticiden geldiği loglardan anlaşılır */
        int item = (p->ctx.index + 1) * ITEM_ID_BASE + produced + 1;

        /* 3. Tampona ekle; yalnızca kapanışta başarısız olur */
        if (buffer_push(p->output_buffer, &p->ctx, item) != BUF_OK) {
            break;
        }
        produced++;
    }

    deadlock_report_finished(p->ctx.detector, p->ctx.index);
    log_info("Üretici %s sonlandı (üretilen: %d).", p->ctx.id, produced);
    return NULL;
}
