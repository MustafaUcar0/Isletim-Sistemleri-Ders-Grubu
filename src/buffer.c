/**
 * @file buffer.c
 * @brief Sınırlı tampon gerçeklemesi (mutex + iki sayma semaforu).
 *
 * Temel kural: önce semafor, sonra mutex. Semafor mutex tutulurken
 * beklenseydi, yer açacak iş parçacığı kilidi alamaz ve sistem kilitlenirdi.
 */

#include "buffer.h"
#include "common/utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Mutex beklerken kapanış ve geri çekilme isteğinin denetlenme aralığı */
#define LOCK_POLL_MS 20

/* -------------------------------------------------------------------------- */
/* Yaşam döngüsü                                                              */
/* -------------------------------------------------------------------------- */

int buffer_init(BoundedBuffer *buf, const char *name, int index, int capacity) {
    if (buf == NULL || name == NULL || capacity <= 0) {
        return -1;
    }

    memset(buf, 0, sizeof(*buf));
    snprintf(buf->name, sizeof(buf->name), "%s", name);
    snprintf(buf->lock_name, sizeof(buf->lock_name), "%s_mutex", buf->name);
    buf->index = index;
    buf->capacity = capacity;
    atomic_init(&buf->shutdown, false);

    buf->items = calloc((size_t)capacity, sizeof(int));
    if (buf->items == NULL) {
        log_error("Tampon '%s' için bellek ayrılamadı (kapasite: %d).", name, capacity);
        return -1;
    }
    if (pthread_mutex_init(&buf->mutex, NULL) != 0) {
        goto fail_items;
    }
    /* Başlangıçta bütün yerler boştur, hiç öğe yoktur */
    if (sem_init(&buf->empty_slots, 0, (unsigned int)capacity) != 0) {
        goto fail_mutex;
    }
    if (sem_init(&buf->full_slots, 0, 0) != 0) {
        goto fail_empty;
    }
    return 0;

    /* Hata durumunda o ana kadar alınan kaynaklar ters sırada bırakılır */
fail_empty:
    sem_destroy(&buf->empty_slots);
fail_mutex:
    pthread_mutex_destroy(&buf->mutex);
fail_items:
    free(buf->items);
    buf->items = NULL;
    return -1;
}

void buffer_destroy(BoundedBuffer *buf) {
    if (buf == NULL || buf->items == NULL) {
        return;
    }
    sem_destroy(&buf->empty_slots);
    sem_destroy(&buf->full_slots);
    pthread_mutex_destroy(&buf->mutex);
    free(buf->items);
    buf->items = NULL;
}

void buffer_shutdown(BoundedBuffer *buf, int wake_threads) {
    if (buf == NULL) {
        return;
    }
    /* Bayrak semaforlardan önce kurulur: uyanan herkes kapanışı mutlaka görür */
    atomic_store(&buf->shutdown, true);
    for (int i = 0; i < wake_threads; i++) {
        sem_post(&buf->empty_slots);
        sem_post(&buf->full_slots);
    }
}

/* -------------------------------------------------------------------------- */
/* Bekleme ve ölçüm                                                           */
/* -------------------------------------------------------------------------- */

/** @brief Sinyalle bölünmelere karşı korumalı semafor beklemesi. */
static void sem_wait_retry(sem_t *sem) {
    while (sem_wait(sem) != 0 && errno == EINTR) {
    }
}

/** @brief Bloke geçen süreyi ilgili sayaca ekler. */
static void add_blocked_time(const WorkerContext *ctx, bool is_mutex, double start_ms) {
    if (ctx->metrics == NULL) {
        return;
    }
    double blocked = get_monotonic_ms() - start_ms;
    if (is_mutex) {
        ctx->metrics->mutex_blocked_ms += blocked;
    } else {
        ctx->metrics->slot_blocked_ms += blocked;
    }
}

void buffer_record_wait(const WorkerContext *ctx, double waited_ms) {
    if (ctx->metrics == NULL) {
        return;
    }
    ctx->metrics->wait_count++;
    ctx->metrics->total_wait_ms += waited_ms;
    if (waited_ms > ctx->metrics->max_wait_ms) {
        ctx->metrics->max_wait_ms = waited_ms;
    }
}

/**
 * @brief Semaforu alır; hemen alınamıyorsa beklemeyi loglar, bildirir ve ölçer.
 */
static BufferResult wait_semaphore(BoundedBuffer *buf, sem_t *sem, const WorkerContext *ctx,
                                   ThreadState state) {
    if (sem_trywait(sem) != 0) {
        double start = get_monotonic_ms();
        log_wait(ctx->id, buf->name, (state == STATE_WAITING_FULL) ? "tampon dolu" : "tampon boş");
        deadlock_report_wait(ctx->detector, ctx->index, buf->index, state);
        sem_wait_retry(sem);
        deadlock_report_running(ctx->detector, ctx->index);
        add_blocked_time(ctx, false, start);
    }
    return atomic_load(&buf->shutdown) ? BUF_SHUTDOWN : BUF_OK;
}

BufferResult buffer_reserve_slot(BoundedBuffer *buf, const WorkerContext *ctx) {
    return wait_semaphore(buf, &buf->empty_slots, ctx, STATE_WAITING_FULL);
}

BufferResult buffer_reserve_item(BoundedBuffer *buf, const WorkerContext *ctx) {
    return wait_semaphore(buf, &buf->full_slots, ctx, STATE_WAITING_EMPTY);
}

void buffer_cancel_slot(BoundedBuffer *buf) {
    sem_post(&buf->empty_slots);
}

void buffer_cancel_item(BoundedBuffer *buf) {
    sem_post(&buf->full_slots);
}

BufferResult buffer_lock(BoundedBuffer *buf, const WorkerContext *ctx) {
    if (pthread_mutex_trylock(&buf->mutex) != 0) {
        double start = get_monotonic_ms();
        BufferResult result = BUF_OK;
        log_wait(ctx->id, buf->lock_name, "kilit başka iş parçacığında");
        deadlock_report_wait(ctx->detector, ctx->index, buf->index, STATE_WAITING_MUTEX);

        /*
         * Kilit kısa dilimlerle beklenir. Her dilimin sonunda iş parçacığı kurban
         * seçilip seçilmediğine ve sistemin kapanıp kapanmadığına bakar; sınırsız
         * beklense kilitlenmiş bir iş parçacığı hiçbir zaman geri çekilemezdi.
         */
        while (sync_mutex_timedlock(&buf->mutex, LOCK_POLL_MS) != 0) {
            if (deadlock_take_abort(ctx->detector, ctx->index)) {
                result = BUF_ABORTED;
                break;
            }
            if (atomic_load(&buf->shutdown)) {
                deadlock_report_running(ctx->detector, ctx->index);
                result = BUF_SHUTDOWN;
                break;
            }
        }
        add_blocked_time(ctx, true, start);
        if (result != BUF_OK) {
            return result;
        }
    }
    deadlock_report_acquire(ctx->detector, ctx->index, buf->index);
    log_lock_acquire(ctx->id, buf->lock_name);
    return BUF_OK;
}

void buffer_unlock(BoundedBuffer *buf, const WorkerContext *ctx) {
    log_lock_release(ctx->id, buf->lock_name);
    deadlock_report_release(ctx->detector, ctx->index, buf->index);
    pthread_mutex_unlock(&buf->mutex);
}

/* -------------------------------------------------------------------------- */
/* Kritik bölge içindeki kuyruk işlemleri                                     */
/* -------------------------------------------------------------------------- */

void buffer_put_locked(BoundedBuffer *buf, const WorkerContext *ctx, int item) {
    buf->items[buf->tail] = item;
    buf->tail = (buf->tail + 1) % buf->capacity;
    buf->count++;
    buf->total_in++;
    if (ctx->metrics != NULL) {
        ctx->metrics->items_produced++;
    }
    log_produce(ctx->id, buf->name, item, buf->count, buf->capacity);
}

int buffer_take_locked(BoundedBuffer *buf, const WorkerContext *ctx) {
    int item = buf->items[buf->head];
    buf->head = (buf->head + 1) % buf->capacity;
    buf->count--;
    buf->total_out++;
    if (ctx->metrics != NULL) {
        ctx->metrics->items_consumed++;
    }
    log_consume(ctx->id, buf->name, item, buf->count, buf->capacity);
    return item;
}

void buffer_signal_item(BoundedBuffer *buf) {
    sem_post(&buf->full_slots);
}

void buffer_signal_slot(BoundedBuffer *buf) {
    sem_post(&buf->empty_slots);
}

/* -------------------------------------------------------------------------- */
/* Tek adımlı ekleme ve çıkarma                                               */
/* -------------------------------------------------------------------------- */

BufferResult buffer_push(BoundedBuffer *buf, const WorkerContext *ctx, int item) {
    if (buf == NULL || ctx == NULL || ctx->id == NULL) {
        return BUF_ERROR;
    }
    double start = get_monotonic_ms();

    /* 1. Boş yer ayır  2. Kilidi al (bekleme süresi bu ikisinin toplamıdır) */
    BufferResult rc = buffer_reserve_slot(buf, ctx);
    if (rc == BUF_OK) {
        rc = buffer_lock(buf, ctx);
        if (rc != BUF_OK) {
            buffer_cancel_slot(buf);
        }
    }
    buffer_record_wait(ctx, get_monotonic_ms() - start);
    if (rc != BUF_OK) {
        return rc;
    }

    /* 3. Kritik bölge  4. Bekleyen bir tüketiciyi uyandır */
    buffer_put_locked(buf, ctx, item);
    buffer_unlock(buf, ctx);
    buffer_signal_item(buf);
    return BUF_OK;
}

BufferResult buffer_pop(BoundedBuffer *buf, const WorkerContext *ctx, int *out_item) {
    if (buf == NULL || ctx == NULL || ctx->id == NULL || out_item == NULL) {
        return BUF_ERROR;
    }
    double start = get_monotonic_ms();

    /* 1. Bir öğe ayır  2. Kilidi al */
    BufferResult rc = buffer_reserve_item(buf, ctx);
    if (rc == BUF_OK) {
        rc = buffer_lock(buf, ctx);
        if (rc != BUF_OK) {
            buffer_cancel_item(buf);
        }
    }
    buffer_record_wait(ctx, get_monotonic_ms() - start);
    if (rc != BUF_OK) {
        return rc;
    }

    /* 3. Kritik bölge  4. Bekleyen bir üreticiyi uyandır */
    *out_item = buffer_take_locked(buf, ctx);
    buffer_unlock(buf, ctx);
    buffer_signal_slot(buf);
    return BUF_OK;
}

/* -------------------------------------------------------------------------- */
/* Durum sorguları                                                            */
/* -------------------------------------------------------------------------- */

int buffer_count(BoundedBuffer *buf) {
    if (buf == NULL) {
        return 0;
    }
    pthread_mutex_lock(&buf->mutex);
    int count = buf->count;
    pthread_mutex_unlock(&buf->mutex);
    return count;
}

bool buffer_is_full(BoundedBuffer *buf) {
    return buf != NULL && buffer_count(buf) >= buf->capacity;
}

bool buffer_is_empty(BoundedBuffer *buf) {
    return buffer_count(buf) == 0;
}
