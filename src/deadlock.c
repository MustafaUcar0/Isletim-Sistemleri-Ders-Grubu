/**
 * @file deadlock.c
 * @brief Bekleme Grafiği (Wait-for Graph) tabanlı kilitlenme tespiti ve çözümü.
 *
 * İki tür kilitlenme aranır:
 *
 *  1. Mutex kilitlenmesi: Bir mutex'in tek sahibi olduğundan bekleyen her iş
 *     parçacığından sahibine tek bir kenar çıkar. Bu kenarlar izlenerek
 *     başlangıca dönülürse döngüsel bekleme vardır.
 *
 *  2. Tampon kilitlenmesi: Dolu tamponu bekleyen bir üreticiyi o tamponun
 *     tüketicilerinden HERHANGİ biri kurtarabilir (boş tamponda ise üreticilerden
 *     biri). Burada tek kenar izlemek yetmez; grafik indirgeme kullanılır:
 *     ilerleyebilen iş parçacıkları işaretlenir, onların kurtarabildikleri de
 *     işaretlenir ve bu, değişiklik kalmayana dek sürer. İşaretlenmeyenler
 *     hiçbir zaman ilerleyemez, yani kilitlenmiştir.
 */

#include "deadlock.h"
#include "common/utils.h"

#include <stdio.h>
#include <string.h>

#define MESSAGE_LEN 512

/* -------------------------------------------------------------------------- */
/* Yaşam döngüsü                                                              */
/* -------------------------------------------------------------------------- */

int deadlock_init(DeadlockDetector *dd, const SystemConfig *config, atomic_bool *running) {
    if (dd == NULL || config == NULL || running == NULL) {
        return -1;
    }

    memset(dd, 0, sizeof(*dd));
    dd->config = config;
    dd->running = running;
    dd->check_interval_ms = 200;
    dd->block_warn_threshold_ms = 1000.0;

    for (int i = 0; i < MAX_BUFFERS; i++) {
        dd->resource_owner[i] = -1;
    }
    for (int i = 0; i < MAX_THREADS; i++) {
        dd->waiting_for[i] = -1;
        dd->state[i] = STATE_READY;
    }

    return (pthread_mutex_init(&dd->lock, NULL) == 0) ? 0 : -1;
}

void deadlock_destroy(DeadlockDetector *dd) {
    if (dd != NULL) {
        pthread_mutex_destroy(&dd->lock);
    }
}

/* -------------------------------------------------------------------------- */
/* İş parçacıklarından gelen bildirimler                                      */
/* -------------------------------------------------------------------------- */

static bool valid_thread(const DeadlockDetector *dd, int t) {
    return dd != NULL && t >= 0 && t < dd->config->thread_count;
}

static bool valid_buffer(const DeadlockDetector *dd, int b) {
    return b >= 0 && b < dd->config->buffer_count;
}

/** @brief Bekleme kaydını temizler (dd->lock tutulurken çağrılır). */
static void clear_wait(DeadlockDetector *dd, int t, ThreadState new_state) {
    dd->waiting_for[t] = -1;
    dd->state[t] = new_state;
    dd->abort_requested[t] = false;
}

void deadlock_report_wait(DeadlockDetector *dd, int thread_idx, int buffer_idx, ThreadState state) {
    if (!valid_thread(dd, thread_idx) || !valid_buffer(dd, buffer_idx)) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    dd->waiting_for[thread_idx] = buffer_idx;
    dd->state[thread_idx] = state;
    dd->blocked_since_ms[thread_idx] = get_monotonic_ms();
    dd->wait_seq[thread_idx]++;

    if (state == STATE_WAITING_MUTEX) {
        dd->mutex_contention[buffer_idx]++;
    } else if (state == STATE_WAITING_FULL) {
        dd->full_waits[buffer_idx]++;
    } else {
        dd->empty_waits[buffer_idx]++;
    }
    pthread_mutex_unlock(&dd->lock);
}

void deadlock_report_running(DeadlockDetector *dd, int thread_idx) {
    if (!valid_thread(dd, thread_idx)) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    clear_wait(dd, thread_idx, STATE_RUNNING);
    pthread_mutex_unlock(&dd->lock);
}

void deadlock_report_finished(DeadlockDetector *dd, int thread_idx) {
    if (!valid_thread(dd, thread_idx)) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    clear_wait(dd, thread_idx, STATE_FINISHED);
    pthread_mutex_unlock(&dd->lock);
}

void deadlock_report_acquire(DeadlockDetector *dd, int thread_idx, int buffer_idx) {
    if (!valid_thread(dd, thread_idx) || !valid_buffer(dd, buffer_idx)) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    dd->resource_owner[buffer_idx] = thread_idx;
    clear_wait(dd, thread_idx, STATE_RUNNING);
    pthread_mutex_unlock(&dd->lock);
}

void deadlock_report_release(DeadlockDetector *dd, int thread_idx, int buffer_idx) {
    if (!valid_thread(dd, thread_idx) || !valid_buffer(dd, buffer_idx)) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    if (dd->resource_owner[buffer_idx] == thread_idx) {
        dd->resource_owner[buffer_idx] = -1;
    }
    pthread_mutex_unlock(&dd->lock);
}

bool deadlock_take_abort(DeadlockDetector *dd, int thread_idx) {
    if (!valid_thread(dd, thread_idx)) {
        return false;
    }
    pthread_mutex_lock(&dd->lock);
    bool aborted = dd->abort_requested[thread_idx];
    if (aborted) {
        clear_wait(dd, thread_idx, STATE_RUNNING);
        dd->recovered_count++;
    }
    pthread_mutex_unlock(&dd->lock);
    return aborted;
}

/* -------------------------------------------------------------------------- */
/* Grafik algoritmaları (tümü dd->lock tutulurken çağrılır)                   */
/* -------------------------------------------------------------------------- */

/** @brief "helper", "waiter" iş parçacığının beklemesini sona erdirebilir mi? */
static bool can_release(const DeadlockDetector *dd, int helper, int waiter) {
    int b = dd->waiting_for[waiter];
    if (helper == waiter) {
        return false;
    }
    switch (dd->state[waiter]) {
        case STATE_WAITING_MUTEX: return dd->resource_owner[b] == helper;
        case STATE_WAITING_FULL:  return dd->config->threads[helper].input_buffer_idx == b;
        case STATE_WAITING_EMPTY: return dd->config->threads[helper].output_buffer_idx == b;
        default:                  return false;
    }
}

/**
 * @brief Grafik indirgeme ile hiçbir zaman ilerleyemeyecek iş parçacıklarını bulur.
 * @param stuck Sonuç: kilitlenmiş iş parçacıkları true olur.
 * @return Kilitlenmiş iş parçacığı sayısı.
 */
static int find_stuck_threads(const DeadlockDetector *dd, bool stuck[MAX_THREADS]) {
    int n = dd->config->thread_count;
    bool can_progress[MAX_THREADS];

    /* Başlangıç: beklemeyen ve sonlanmamış herkes ilerleyebilir */
    for (int i = 0; i < n; i++) {
        can_progress[i] = (dd->waiting_for[i] < 0 && dd->state[i] != STATE_FINISHED);
        /* Sahibi olmayan bir mutex'i bekleyen de birazdan kilidi alacaktır */
        if (dd->state[i] == STATE_WAITING_MUTEX && dd->resource_owner[dd->waiting_for[i]] < 0) {
            can_progress[i] = true;
        }
    }

    /* Yayılım: ilerleyebilen biri tarafından kurtarılabilenler de ilerleyebilir */
    bool changed = true;
    while (changed) {
        changed = false;
        for (int w = 0; w < n; w++) {
            if (can_progress[w] || dd->waiting_for[w] < 0) {
                continue;
            }
            for (int h = 0; h < n; h++) {
                if (can_progress[h] && can_release(dd, h, w)) {
                    can_progress[w] = true;
                    changed = true;
                    break;
                }
            }
        }
    }

    int count = 0;
    for (int i = 0; i < n; i++) {
        stuck[i] = (!can_progress[i] && dd->waiting_for[i] >= 0);
        count += stuck[i] ? 1 : 0;
    }
    return count;
}

/**
 * @brief "start" düğümünden kilitli komşulara ilerleyerek bir döngü bulur.
 * @param cycle Döngüdeki iş parçacıkları (bekleme sırasıyla).
 * @return Döngü uzunluğu; döngü yoksa 0.
 */
static int trace_cycle(const DeadlockDetector *dd, const bool stuck[MAX_THREADS],
                       int start, int cycle[MAX_THREADS]) {
    int n = dd->config->thread_count;
    int position[MAX_THREADS];   /* Düğümün yol üzerindeki sırası (-1: uğranmadı) */
    int path[MAX_THREADS];
    int len = 0;
    for (int i = 0; i < n; i++) {
        position[i] = -1;
    }

    int current = start;
    while (current >= 0) {
        if (position[current] >= 0) {
            /* Daha önce uğranan düğüme dönüldü: yolun bu kısmı döngüdür */
            int first = position[current];
            for (int i = first; i < len; i++) {
                cycle[i - first] = path[i];
            }
            return len - first;
        }
        position[current] = len;
        path[len++] = current;

        int next = -1;
        for (int h = 0; h < n && next < 0; h++) {
            if (stuck[h] && can_release(dd, h, current)) {
                next = h;
            }
        }
        current = next;
    }
    return 0;
}

static const char *wait_reason(ThreadState state) {
    switch (state) {
        case STATE_WAITING_MUTEX: return "mutex";
        case STATE_WAITING_FULL:  return "dolu";
        case STATE_WAITING_EMPTY: return "boş";
        default:                  return "-";
    }
}

/** @brief Metnin sonuna taşma olmadan ekleme yapar. */
static void append_text(char *msg, const char *text) {
    size_t used = strlen(msg);
    if (used + 1 < MESSAGE_LEN) {
        snprintf(msg + used, MESSAGE_LEN - used, "%s", text);
    }
}

/** @brief Döngüyü "C1 -[B mutex]-> C3 -[A mutex]-> C1" biçiminde yazar. */
static void format_cycle(const DeadlockDetector *dd, const int *cycle, int len, char *msg) {
    char part[2 * MAX_NAME_LEN + 32];
    msg[0] = '\0';
    for (int i = 0; i < len; i++) {
        int t = cycle[i];
        snprintf(part, sizeof(part), "%s -[%s %s]-> ", dd->config->threads[t].id,
                 dd->config->buffers[dd->waiting_for[t]].name, wait_reason(dd->state[t]));
        append_text(msg, part);
    }
    append_text(msg, dd->config->threads[cycle[0]].id);
}

/** @brief Bütün bloke iş parçacıklarını "P1(A mutex, 180 ms)" biçiminde listeler. */
static void format_blocked(const DeadlockDetector *dd, double now, char *msg) {
    char part[2 * MAX_NAME_LEN + 48];
    msg[0] = '\0';
    for (int i = 0; i < dd->config->thread_count; i++) {
        if (dd->waiting_for[i] < 0) {
            continue;
        }
        snprintf(part, sizeof(part), "%s%s(%s %s, %.0f ms)", (msg[0] != '\0') ? ", " : "",
                 dd->config->threads[i].id, dd->config->buffers[dd->waiting_for[i]].name,
                 wait_reason(dd->state[i]), now - dd->blocked_since_ms[i]);
        append_text(msg, part);
    }
}

/** @brief Her kilidin sahibini ve bekleyen sayısını yazar (kaynak çekişmesi anlık görüntüsü). */
static void format_contention(const DeadlockDetector *dd, char *msg) {
    char part[2 * MAX_NAME_LEN + 64];
    msg[0] = '\0';
    for (int b = 0; b < dd->config->buffer_count; b++) {
        int waiters = 0;
        for (int i = 0; i < dd->config->thread_count; i++) {
            waiters += (dd->waiting_for[i] == b) ? 1 : 0;
        }
        int owner = dd->resource_owner[b];
        snprintf(part, sizeof(part), "%s%s_mutex sahibi: %s, %s bekleyen: %d",
                 (b > 0) ? " | " : "", dd->config->buffers[b].name,
                 (owner >= 0) ? dd->config->threads[owner].id : "yok",
                 dd->config->buffers[b].name, waiters);
        append_text(msg, part);
    }
}

/**
 * @brief Yeni bir kilitlenmeyi sayar, kullanıcıya gösterir ve gerekirse kurban seçer.
 */
static void handle_new_deadlock(DeadlockDetector *dd, const int *members, int count,
                                bool is_cycle, double now) {
    char msg[MESSAGE_LEN];
    double formed_at = 0.0;   /* Kilitlenme, son üye beklemeye geçtiği anda oluşur */
    bool all_mutex = true;

    for (int i = 0; i < count; i++) {
        int t = members[i];
        if (dd->blocked_since_ms[t] > formed_at) {
            formed_at = dd->blocked_since_ms[t];
        }
        all_mutex = all_mutex && (dd->state[t] == STATE_WAITING_MUTEX);
    }
    dd->deadlock_count++;
    dd->total_detect_latency_ms += now - formed_at;

    if (is_cycle) {
        format_cycle(dd, members, count, msg);
        log_deadlock("KİLİTLENME #%llu TESPİT EDİLDİ! Döngüsel bekleme: %s",
                     (unsigned long long)dd->deadlock_count, msg);
    } else {
        log_deadlock("KİLİTLENME #%llu TESPİT EDİLDİ! Bekleyenleri kurtarabilecek iş parçacığı yok.",
                     (unsigned long long)dd->deadlock_count);
    }
    format_blocked(dd, now, msg);
    log_deadlock("  Bloke iş parçacıkları: %s", msg);
    format_contention(dd, msg);
    log_deadlock("  Kaynak çekişmesi: %s", msg);

    /*
     * Çözme: yalnızca mutex döngülerinde yapılır; döngüdeki en az kurban seçilmiş
     * iş parçacığından elindeki kilidi bırakması istenir.
     */
    if (is_cycle && all_mutex && dd->config->recovery_mode) {
        int victim = members[0];
        for (int i = 1; i < count; i++) {
            if (dd->victim_count[members[i]] < dd->victim_count[victim]) {
                victim = members[i];
            }
        }
        dd->victim_count[victim]++;
        dd->abort_requested[victim] = true;
        log_deadlock("  Çözüm: %s kurban seçildi, kilitlerini bırakıp geri çekilecek.",
                     dd->config->threads[victim].id);
    }
}

/**
 * @brief Kaç üyenin şu anki beklemesinin daha önce bir kilitlenmede sayıldığını döndürür.
 *
 * Mutex döngüsünde bütün üyeler sayılmışsa döngü aynıdır. Çözme sonrasında
 * hâlâ bekleyen bir üye, YENİ bir iş parçacığıyla tekrar döngüye girebilir;
 * bu ayrı bir kilitlenmedir. Tampon kilitlenmesi ise kendiliğinden çözülmez,
 * zamanla yeni üyeler katılarak büyür; tek bir sayılmış üye aynı olay demektir.
 */
static int count_already_counted(const DeadlockDetector *dd, const int *members, int count) {
    int counted = 0;
    for (int i = 0; i < count; i++) {
        counted += (dd->counted_seq[members[i]] == dd->wait_seq[members[i]]) ? 1 : 0;
    }
    return counted;
}

int deadlock_check_once(DeadlockDetector *dd) {
    if (dd == NULL) {
        return 0;
    }

    int found = 0;
    int cycle[MAX_THREADS];
    int members[MAX_THREADS];
    bool stuck[MAX_THREADS];
    bool handled[MAX_THREADS] = { false };

    pthread_mutex_lock(&dd->lock);
    double now = get_monotonic_ms();
    int n = dd->config->thread_count;

    if (find_stuck_threads(dd, stuck) > 0) {
        /* 1. Mutex döngüleri: sahiplik bilgisi kesin olduğundan hemen bildirilir */
        bool mutex_cycle = false;
        for (int i = 0; i < n; i++) {
            if (!stuck[i] || handled[i] || dd->state[i] != STATE_WAITING_MUTEX) {
                continue;
            }
            int len = trace_cycle(dd, stuck, i, cycle);
            bool only_mutex = (len > 0);
            for (int k = 0; k < len; k++) {
                only_mutex = only_mutex && (dd->state[cycle[k]] == STATE_WAITING_MUTEX);
            }
            if (!only_mutex) {
                continue;
            }
            mutex_cycle = true;
            if (!handled[cycle[0]] && count_already_counted(dd, cycle, len) < len) {
                handle_new_deadlock(dd, cycle, len, true, now);
                found++;
            }
            for (int k = 0; k < len; k++) {
                handled[cycle[k]] = true;
                dd->counted_seq[cycle[k]] = dd->wait_seq[cycle[k]];
            }
        }

        /*
         * 2. Tampon kilitlenmesi: semafor uyandırması ile bildirim arasında çok kısa
         * bir gecikme olabilir. Yanlış alarm vermemek için aynı beklemelerin iki
         * ardışık taramada da kilitli görünmesi şarttır.
         */
        if (!mutex_cycle) {
            int count = 0;
            bool confirmed = true;
            for (int i = 0; i < n; i++) {
                if (stuck[i]) {
                    members[count++] = i;
                    confirmed = confirmed && (dd->prev_seq[i] == dd->wait_seq[i]);
                }
            }
            if (confirmed) {
                if (count_already_counted(dd, members, count) == 0) {
                    int len = trace_cycle(dd, stuck, members[0], cycle);
                    if (len > 0) {
                        handle_new_deadlock(dd, cycle, len, true, now);
                    } else {
                        handle_new_deadlock(dd, members, count, false, now);
                    }
                    found++;
                }
                for (int i = 0; i < count; i++) {
                    dd->counted_seq[members[i]] = dd->wait_seq[members[i]];
                }
            }
        }
    }

    /* Bir sonraki taramadaki doğrulama için kilitli görünen beklemeleri sakla */
    for (int i = 0; i < n; i++) {
        dd->prev_seq[i] = stuck[i] ? dd->wait_seq[i] : 0;
    }

    /* 3. Kilitlenme olmasa da uzun süredir bloke olanları bir kez bildir */
    for (int i = 0; i < n; i++) {
        double blocked_ms = now - dd->blocked_since_ms[i];
        if (dd->waiting_for[i] >= 0 && blocked_ms >= dd->block_warn_threshold_ms &&
            dd->warned_seq[i] != dd->wait_seq[i]) {
            dd->warned_seq[i] = dd->wait_seq[i];
            log_blocked("İş parçacığı %s, %.0f ms'dir bloke (beklenen: %s, neden: %s)",
                        dd->config->threads[i].id, blocked_ms,
                        dd->config->buffers[dd->waiting_for[i]].name, wait_reason(dd->state[i]));
        }
    }

    pthread_mutex_unlock(&dd->lock);
    return found;
}

void *deadlock_monitor_thread_func(void *arg) {
    DeadlockDetector *dd = (DeadlockDetector *)arg;
    if (dd == NULL) {
        return NULL;
    }

    log_info("Kilitlenme izleyici başlatıldı (periyot: %d ms, çözme: %s).",
             dd->check_interval_ms, dd->config->recovery_mode ? "açık" : "kapalı");

    while (atomic_load(dd->running)) {
        sleep_ms(dd->check_interval_ms);
        if (atomic_load(dd->running)) {
            deadlock_check_once(dd);
        }
    }

    log_info("Kilitlenme izleyici sonlandı.");
    return NULL;
}
