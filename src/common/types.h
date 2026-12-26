/**
 * @file types.h
 * @brief Proje genelinde 3 grup üyesi tarafından ortak kullanılacak veri yapıları ve sabitler.
 *
 * Bu başlık dosyası; Yapılandırma Ayrıştırıcısı (Üye 1), Üretici-Tüketici ve Tampon
 * Sistemi (Üye 2) ile Kilitlenme Tespiti ve Metrik Modülü (Üye 3) arasındaki
 * veri sözleşmesini (interface contract) tanımlar.
 */

#ifndef TYPES_H
#define TYPES_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* -------------------------------------------------------------------------- */
/* Sabitler ve Sınır Değerleri                                                */
/* -------------------------------------------------------------------------- */

#define MAX_NAME_LEN        32   /* Tampon ve iş parçacığı kimlik (ID) uzunluğu */
#define MAX_BUFFERS         16   /* Sistemdeki maksimum paylaşılan tampon sayısı */
#define MAX_THREADS         64   /* Sistemdeki maksimum iş parçacığı sayısı */
#define MIN_THREADS         3    /* Ödev gereksinimi: en az 3 iş parçacığı */
#define MAX_LINE_LEN        256  /* Yapılandırma dosyası maksimum satır uzunluğu */
#define INVALID_BUF_INDEX   (-1) /* Kullanılmayan tampon indisi */

/* -------------------------------------------------------------------------- */
/* İş Parçacığı Rolleri ve Durumları                                          */
/* -------------------------------------------------------------------------- */

/**
 * @brief Bir iş parçacığının sistemdeki rolünü belirtir.
 *
 * - ROLE_PRODUCER: Yalnızca veri üretip bir tampona ekler (örn. P1>A).
 * - ROLE_CONSUMER: Yalnızca bir tampondan veri tüketir (örn. A>C1).
 * - ROLE_CONSUMER_PRODUCER: Bir tampondan tüketip işledikten sonra başka bir
 *   tampona üretir (örn. B>C3>A).
 */
typedef enum {
    ROLE_PRODUCER = 0,
    ROLE_CONSUMER = 1,
    ROLE_CONSUMER_PRODUCER = 2
} ThreadRole;

/**
 * @brief İş parçacığının anlık çalışma durumu (Üye 3 deadlock takibi için).
 */
typedef enum {
    STATE_READY = 0,          /* Çalışmaya hazır */
    STATE_RUNNING = 1,        /* Aktif üretim/tüketim/hesaplama yapıyor */
    STATE_WAITING_MUTEX = 2,  /* Bir tampon kilidini (mutex) bekliyor */
    STATE_WAITING_FULL = 3,   /* Tampon dolu olduğu için boş yer bekliyor */
    STATE_WAITING_EMPTY = 4,  /* Tampon boş olduğu için veri bekliyor */
    STATE_FINISHED = 5        /* Çalışma süresi doldu, sonlandı */
} ThreadState;

/* -------------------------------------------------------------------------- */
/* Yapılandırma Veri Yapıları (Üye 1 tarafından doldurulur)                   */
/* -------------------------------------------------------------------------- */

/**
 * @brief Tek bir paylaşılan sınırlı tamponun yapılandırma bilgisi.
 * Örnek satır: A[22]
 */
typedef struct {
    char name[MAX_NAME_LEN];  /* Tampon adı (örn. "A", "B") */
    int capacity;             /* Tamponun maksimum öğe kapasitesi */
} BufferConfig;

/**
 * @brief Tek bir üretici veya tüketici iş parçacığının yapılandırma bilgisi.
 * Örnek satırlar: P1>A, A>C1, B>C3>A, P1:2
 */
typedef struct {
    char id[MAX_NAME_LEN];    /* İş parçacığı kimliği (örn. "P1", "C1", "C3") */
    ThreadRole role;          /* Üretici, Tüketici veya Tüketici-Üretici */
    int input_buffer_idx;     /* Tüketim yapılan tampon indisi (yoksa -1) */
    int output_buffer_idx;    /* Üretim yapılan tampon indisi (yoksa -1) */
    int interval_ms;          /* Üretim/tüketim bekleme süresi (milisaniye) */
    bool has_interval;        /* Süre satırının (P1:2 vb.) tanımlanıp tanımlanmadığı */
} ThreadConfig;

/**
 * @brief Yapılandırma dosyasından ayrıştırılan tüm sistem ayarları.
 */
typedef struct {
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;

    ThreadConfig threads[MAX_THREADS];
    int thread_count;

    int duration_sec;         /* Uygulamanın çalışma süresi (saniye, örn. t:60) */
    bool has_duration;        /* t:<süre> satırının tanımlanıp tanımlanmadığı */
    bool deadlock_mode;       /* İsteğe bağlı: Deney 3 için yapay kilitlenme modu */
    bool recovery_mode;       /* Tespit edilen kilitlenme çözülsün mü? (varsayılan: evet) */
} SystemConfig;

/* -------------------------------------------------------------------------- */
/* Performans Metrikleri Yapısı                                               */
/* -------------------------------------------------------------------------- */

/**
 * @brief Her iş parçacığı için toplanacak performans istatistikleri.
 *
 * Her kaydı yalnızca sahibi olan iş parçacığı günceller; ana iş parçacığı
 * değerleri pthread_join() sonrasında okur. Bu nedenle ayrıca kilit gerekmez.
 */
typedef struct {
    char thread_id[MAX_NAME_LEN];
    uint64_t items_produced;      /* Üretilen toplam öğe sayısı */
    uint64_t items_consumed;      /* Tüketilen toplam öğe sayısı */
    uint64_t wait_count;          /* Tampon işlemi sayısı (ortalama hesabının paydası) */
    double total_wait_ms;         /* Tampona erişene kadar geçen toplam süre (ms) */
    double max_wait_ms;           /* Tek işlemde görülen en uzun bekleme (ms) */
    double slot_blocked_ms;       /* Tampon dolu/boş olduğu için bloke kalınan süre (ms) */
    double mutex_blocked_ms;      /* Mutex başkasında olduğu için bloke kalınan süre (ms) */
    uint64_t rollback_count;      /* Kilitlenme çözümünde kurban seçilme sayısı */
} ThreadMetrics;

/**
 * @brief Sistem geneli performans özeti.
 */
typedef struct {
    ThreadMetrics per_thread[MAX_THREADS];
    int thread_count;
    uint64_t total_produced;
    uint64_t total_consumed;
    int remaining[MAX_BUFFERS];   /* Kapanışta her tamponda kalan öğe sayısı */
    uint64_t buffer_in[MAX_BUFFERS];  /* Her tampona eklenen toplam öğe */
    uint64_t buffer_out[MAX_BUFFERS]; /* Her tampondan alınan toplam öğe */
    double elapsed_sec;           /* Gerçekleşen çalışma süresi (sn) */
    double cpu_usage_percent;     /* CPU kullanımı (tek çekirdeğe göre yüzde) */
} SystemMetrics;

#endif /* TYPES_H */
