/**
 * @file deadlock.h
 * @brief Kilitlenme (Deadlock) tespit ve çözme modülü arayüzü.
 *
 * Ödev yönergesi Bölüm 1.d uyarınca:
 *  - Döngüsel beklemeyi (circular wait) Bekleme Grafiği üzerinde arar,
 *  - Bloke olmuş iş parçacıklarını kullanıcıya bildirir,
 *  - Kaynak çekişmesini (resource contention) tampon bazında sayar,
 *  - İstenirse bir kurban seçip geri çektirerek kilitlenmeyi çözer.
 */

#ifndef DEADLOCK_H
#define DEADLOCK_H

#include "common/types.h"
#include "common/sync_compat.h"

/**
 * @brief Kilitlenme izleyicinin tüm durumu. "lock" dışındaki alanlar bu kilitle korunur.
 */
typedef struct {
    const SystemConfig *config;              /* Sistem yapılandırması (salt okunur) */
    atomic_bool *running;                    /* Uygulama çalışma bayrağı */
    pthread_mutex_t lock;                    /* Aşağıdaki grafik verilerini korur */

    /* Kaynak tahsis bilgisi: kim neyi tutuyor, kim neyi bekliyor */
    int resource_owner[MAX_BUFFERS];         /* Tampon kilidinin sahibi (-1: boşta) */
    int waiting_for[MAX_THREADS];            /* Beklenen tampon indisi (-1: beklemiyor) */
    ThreadState state[MAX_THREADS];          /* Beklemenin türü (mutex / dolu / boş) */
    double blocked_since_ms[MAX_THREADS];    /* Beklemenin başladığı an */

    /*
     * Her yeni beklemede artan sıra numarası. Bir beklemenin "aynı bekleme" olup
     * olmadığı bununla anlaşılır; tek kilitlenmenin tekrar sayılması böyle önlenir.
     */
    uint64_t wait_seq[MAX_THREADS];
    uint64_t prev_seq[MAX_THREADS];          /* Önceki taramada kilitli görülen bekleme */
    uint64_t counted_seq[MAX_THREADS];       /* Kilitlenme olarak sayılmış bekleme */
    uint64_t warned_seq[MAX_THREADS];        /* "Uzun süredir bloke" diye bildirilmiş bekleme */

    /* Kaynak çekişmesi sayaçları (tampon bazında) */
    uint64_t mutex_contention[MAX_BUFFERS];  /* Kilit başkasındayken yapılan istek */
    uint64_t full_waits[MAX_BUFFERS];        /* Tampon doluyken bekleyen üretim */
    uint64_t empty_waits[MAX_BUFFERS];       /* Tampon boşken bekleyen tüketim */

    /* Kilitlenmeyi çözme (kurban geri çekme) */
    bool abort_requested[MAX_THREADS];       /* Kurbana "kilitlerini bırak" isteği */
    uint64_t victim_count[MAX_THREADS];      /* Adil seçim: kaç kez kurban oldu */

    /* İstatistikler */
    uint64_t deadlock_count;                 /* Birbirinden farklı kilitlenme sayısı */
    uint64_t recovered_count;                /* Geri çekilme ile çözülen kilitlenme sayısı */
    double total_detect_latency_ms;          /* Oluşma ile tespit arasındaki toplam süre */

    int check_interval_ms;                   /* Tarama periyodu (200 ms) */
    double block_warn_threshold_ms;          /* Uzun bloke uyarı eşiği (1000 ms) */
} DeadlockDetector;

/** @brief Modülü ilklendirir. @return 0 başarılıysa, -1 hata durumunda. */
int deadlock_init(DeadlockDetector *dd, const SystemConfig *config, atomic_bool *running);

/** @brief Modülün kaynaklarını serbest bırakır. */
void deadlock_destroy(DeadlockDetector *dd);

/**
 * @brief İş parçacığının GERÇEKTEN beklemeye geçtiğini bildirir ve çekişmeyi sayar.
 * @param state STATE_WAITING_MUTEX, STATE_WAITING_FULL veya STATE_WAITING_EMPTY.
 */
void deadlock_report_wait(DeadlockDetector *dd, int thread_idx, int buffer_idx, ThreadState state);

/** @brief Beklemenin bittiğini, iş parçacığının yeniden çalıştığını bildirir. */
void deadlock_report_running(DeadlockDetector *dd, int thread_idx);

/** @brief İş parçacığının sonlandığını bildirir. */
void deadlock_report_finished(DeadlockDetector *dd, int thread_idx);

/** @brief Tampon kilidinin alındığını bildirir (kilit alındıktan hemen sonra çağrılır). */
void deadlock_report_acquire(DeadlockDetector *dd, int thread_idx, int buffer_idx);

/** @brief Tampon kilidinin bırakılacağını bildirir (kilit bırakılmadan hemen önce çağrılır). */
void deadlock_report_release(DeadlockDetector *dd, int thread_idx, int buffer_idx);

/**
 * @brief İş parçacığı kurban seçildiyse isteği kabul edip true döndürür.
 */
bool deadlock_take_abort(DeadlockDetector *dd, int thread_idx);

/**
 * @brief Bir kez tarama yapar.
 * @return Bu taramada ilk kez görülen kilitlenme sayısı.
 */
int deadlock_check_once(DeadlockDetector *dd);

/** @brief Periyodik tarama yapan izleyici iş parçacığı (pthread_create uyumlu). */
void *deadlock_monitor_thread_func(void *arg);

#endif /* DEADLOCK_H */
