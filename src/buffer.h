/**
 * @file buffer.h
 * @brief Paylaşılan sınırlı tampon (Bounded Buffer) ve senkronizasyon arayüzü.
 *
 * Dairesel kuyruk yapısındadır. Karşılıklı dışlama için mutex, dolu/boş
 * denetimi için iki sayma semaforu kullanır. Her bekleme burada ölçülür ve
 * kilitlenme modülüne burada bildirilir; böylece üretici ve tüketici kodları sade kalır.
 */

#ifndef BUFFER_H
#define BUFFER_H

#include "deadlock.h"
#include "common/types.h"
#include "common/sync_compat.h"

/** @brief Tampon işlemlerinin dönüş değerleri. */
typedef enum {
    BUF_OK = 0,         /* İşlem tamamlandı */
    BUF_SHUTDOWN = 1,   /* Sistem kapanıyor, işlem yapılmadı */
    BUF_ABORTED = 2,    /* İş parçacığı kilitlenme kurbanı seçildi, kilit alınmadı */
    BUF_ERROR = -1      /* Geçersiz parametre */
} BufferResult;

/** @brief Tampon işlemini yapan iş parçacığının kimlik bilgileri. */
typedef struct {
    const char *id;               /* Loglarda görünen kimlik (örn. "P1") */
    int index;                    /* SystemConfig->threads içindeki indis */
    DeadlockDetector *detector;   /* Kilitlenme izleyici (testlerde NULL olabilir) */
    ThreadMetrics *metrics;       /* Ölçüm kaydı (NULL olabilir) */
} WorkerContext;

/** @brief İş parçacığı güvenli sınırlı dairesel tampon. */
typedef struct {
    char name[MAX_NAME_LEN];          /* Tampon adı (örn. "A") */
    char lock_name[MAX_NAME_LEN + 8]; /* Loglardaki kilit adı (örn. "A_mutex") */
    int index;                        /* SystemConfig->buffers içindeki indis */

    int *items;                       /* Dairesel veri dizisi */
    int capacity;                     /* En fazla öğe sayısı */
    int head;                         /* Sıradaki tüketim indisi */
    int tail;                         /* Sıradaki üretim indisi */
    int count;                        /* Anlık öğe sayısı */
    uint64_t total_in;                /* Eklenen toplam öğe (veri bütünlüğü denetimi) */
    uint64_t total_out;               /* Alınan toplam öğe (veri bütünlüğü denetimi) */

    pthread_mutex_t mutex;            /* Yukarıdaki alanları koruyan kilit */
    sem_t empty_slots;                /* Boş yer sayısı: üreticiler bunu bekler */
    sem_t full_slots;                 /* Dolu yer sayısı: tüketiciler bunu bekler */

    atomic_bool shutdown;             /* Kontrollü kapanış bayrağı */
} BoundedBuffer;

/* ---- Yaşam döngüsü ---- */

/** @brief Tamponu ilklendirir. @return 0 başarılıysa, -1 hata durumunda. */
int buffer_init(BoundedBuffer *buf, const char *name, int index, int capacity);

/** @brief Tamponun belleğini, kilidini ve semaforlarını serbest bırakır. */
void buffer_destroy(BoundedBuffer *buf);

/** @brief Kapanışı başlatır ve bekleyen en fazla wake_threads iş parçacığını uyandırır. */
void buffer_shutdown(BoundedBuffer *buf, int wake_threads);

/* ---- Tek adımlı işlemler (olağan kullanım) ---- */

/** @brief Öğe ekler; tampon doluysa yer açılana kadar bekler. */
BufferResult buffer_push(BoundedBuffer *buf, const WorkerContext *ctx, int item);

/** @brief Öğe alır ve tampondan siler; tampon boşsa veri gelene kadar bekler. */
BufferResult buffer_pop(BoundedBuffer *buf, const WorkerContext *ctx, int *out_item);

/* ---- Yapı taşları (Deney 3'te iki kilidi iç içe almak için) ---- */

/** @brief Tamponda bir boş yer ayırır; tampon doluysa bekler. */
BufferResult buffer_reserve_slot(BoundedBuffer *buf, const WorkerContext *ctx);

/** @brief Tampondaki bir öğeyi ayırır; tampon boşsa bekler. */
BufferResult buffer_reserve_item(BoundedBuffer *buf, const WorkerContext *ctx);

/** @brief buffer_reserve_slot ile ayrılan yeri kullanmadan geri verir. */
void buffer_cancel_slot(BoundedBuffer *buf);

/** @brief buffer_reserve_item ile ayrılan öğeyi almadan geri verir. */
void buffer_cancel_item(BoundedBuffer *buf);

/** @brief Tampon kilidini alır. Kurban seçilirse BUF_ABORTED ile vazgeçer. */
BufferResult buffer_lock(BoundedBuffer *buf, const WorkerContext *ctx);

/** @brief Tampon kilidini bırakır. */
void buffer_unlock(BoundedBuffer *buf, const WorkerContext *ctx);

/** @brief Ayrılmış yere öğeyi yazar (kilit tutulurken çağrılmalıdır). */
void buffer_put_locked(BoundedBuffer *buf, const WorkerContext *ctx, int item);

/** @brief Ayrılmış öğeyi alıp tampondan siler (kilit tutulurken çağrılmalıdır). */
int buffer_take_locked(BoundedBuffer *buf, const WorkerContext *ctx);

/** @brief Yeni öğe eklendiğini bekleyen tüketicilere duyurur. */
void buffer_signal_item(BoundedBuffer *buf);

/** @brief Yer açıldığını bekleyen üreticilere duyurur. */
void buffer_signal_slot(BoundedBuffer *buf);

/** @brief Bir tampon işleminde beklenen süreyi (ms) ortalama hesabına ekler. */
void buffer_record_wait(const WorkerContext *ctx, double waited_ms);

/* ---- Durum sorguları ---- */

/** @brief Tampon şu an dolu mu? */
bool buffer_is_full(BoundedBuffer *buf);

/** @brief Tampon şu an boş mu? */
bool buffer_is_empty(BoundedBuffer *buf);

/** @brief Tampondaki anlık öğe sayısı. */
int buffer_count(BoundedBuffer *buf);

#endif /* BUFFER_H */
