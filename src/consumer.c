/**
 * @file consumer.c
 * @brief Tüketici ve Tüketici-Üretici iş parçacığı gerçeklemesi.
 */

#include "consumer.h"
#include "common/utils.h"

/** @brief Tüketilen veriyi "işler"; hesaplama süresi sleep ile simüle edilir. */
static int process_item(const ConsumerArgs *c, int item) {
    sleep_ms(c->config->interval_ms);
    return item + 1;
}

/**
 * @brief Olağan çalışma adımı: öğeyi al, işle, gerekiyorsa hedef tampona ekle.
 *
 * İki tampon kilidi hiçbir zaman aynı anda tutulmaz (tut-ve-bekle koşulu
 * bozulur); bu nedenle bu adım mutex kilitlenmesine yol açamaz.
 */
static BufferResult run_normal_step(ConsumerArgs *c) {
    int item = 0;
    BufferResult rc = buffer_pop(c->input_buffer, &c->ctx, &item);
    if (rc != BUF_OK) {
        return rc;
    }

    int processed = process_item(c, item);

    /* Hedef tampon yalnızca tüketici-üreticide vardır (ör. B>C3>A); düz tüketicide NULL'dır */
    if (c->output_buffer != NULL) {
        rc = buffer_push(c->output_buffer, &c->ctx, processed);
    }
    return rc;
}

/**
 * @brief Deney 3 adımı: iki tamponun kilidini iç içe alarak öğe aktarır.
 *
 * Kilit sırası "önce girdi, sonra çıktı" olduğundan A>C1>B önce A'yı,
 * B>C3>A önce B'yi kilitler. İlk kilit tutulurken işlem yapıldığı için
 * ikisi birbirini beklemeye başlar: döngüsel bekleme.
 *
 * İş parçacığı kurban seçilirse elindeki kilidi ve ayırdığı yerleri geri
 * verir. Öğe o ana kadar tampondan alınmadığından veri kaybı olmaz.
 */
static BufferResult run_deadlock_step(ConsumerArgs *c) {
    BoundedBuffer *in = c->input_buffer;
    BoundedBuffer *out = c->output_buffer;
    const WorkerContext *ctx = &c->ctx;

    double start = get_monotonic_ms();
    double waited = 0.0;   /* Yalnızca beklenen süre; işleme (sleep) süresi hariç */

    /* 1. Girdide bir öğe, çıktıda bir boş yer ayır (henüz kilit yok) */
    BufferResult rc = buffer_reserve_item(in, ctx);
    if (rc != BUF_OK) {
        buffer_record_wait(ctx, get_monotonic_ms() - start);
        return rc;
    }
    rc = buffer_reserve_slot(out, ctx);
    if (rc != BUF_OK) {
        buffer_cancel_item(in);
        buffer_record_wait(ctx, get_monotonic_ms() - start);
        return rc;
    }

    /* 2. Birinci kilit */
    rc = buffer_lock(in, ctx);
    waited = get_monotonic_ms() - start;
    if (rc == BUF_OK) {
        /* 3. İlk kilidi bırakmadan işlem yap: zıt sıradakilere kilidi kapma fırsatı verir */
        sleep_ms(c->config->interval_ms);

        /* 4. İkinci kilit: kilitlenme burada oluşur */
        start = get_monotonic_ms();
        rc = buffer_lock(out, ctx);
        waited += get_monotonic_ms() - start;
        if (rc == BUF_OK) {
            int item = buffer_take_locked(in, ctx);
            buffer_put_locked(out, ctx, item + 1);
            buffer_unlock(out, ctx);
            buffer_unlock(in, ctx);
            /* Kilitler bırakıldıktan sonra haber ver: uyanan iş parçacığı bu kilitlere takılmaz */
            buffer_signal_item(out);
            buffer_signal_slot(in);
            buffer_record_wait(ctx, waited);
            return BUF_OK;
        }
        buffer_unlock(in, ctx);
    }

    /* 5. Vazgeçildi: ayrılanları geri ver */
    buffer_record_wait(ctx, waited);
    buffer_cancel_item(in);
    buffer_cancel_slot(out);
    if (rc == BUF_ABORTED) {
        log_deadlock("  %s geri çekildi, kilitlerini bıraktı; işlemi yeniden deneyecek.", ctx->id);
        if (ctx->metrics != NULL) {
            ctx->metrics->rollback_count++;
        }
        /* Aynı döngünün hemen yeniden kurulmaması için kısa bir süre bekle */
        sleep_ms(2 * c->config->interval_ms);
        /* Geri çekilme hata değildir: BUF_OK dönünce ana döngü adımı yeniden dener */
        return BUF_OK;
    }
    return rc;
}

void *consumer_thread_func(void *arg) {
    ConsumerArgs *c = (ConsumerArgs *)arg;
    if (c == NULL || c->config == NULL || c->input_buffer == NULL || c->running == NULL) {
        return NULL;
    }

    bool chained = (c->output_buffer != NULL);
    /* İki ayrı kilit yoksa zıt sıra da olamaz */
    bool nested_locks = c->deadlock_mode && chained && c->output_buffer != c->input_buffer;

    if (chained) {
        log_info("Tüketici-Üretici %s başlatıldı: %s -> %s (süre: %d ms)%s", c->ctx.id,
                 c->input_buffer->name, c->output_buffer->name, c->config->interval_ms,
                 nested_locks ? " [iç içe kilitleme]" : "");
    } else {
        log_info("Tüketici %s başlatıldı <- %s (süre: %d ms)",
                 c->ctx.id, c->input_buffer->name, c->config->interval_ms);
    }

    while (atomic_load(c->running)) {
        BufferResult rc = nested_locks ? run_deadlock_step(c) : run_normal_step(c);
        if (rc != BUF_OK) {
            break; /* Sistem kapanıyor */
        }
    }

    deadlock_report_finished(c->ctx.detector, c->ctx.index);
    log_info("%s %s sonlandı.", chained ? "Tüketici-Üretici" : "Tüketici", c->ctx.id);
    return NULL;
}
