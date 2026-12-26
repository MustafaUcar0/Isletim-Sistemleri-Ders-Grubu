/**
 * @file consumer.h
 * @brief Tüketici (Consumer) ve Tüketici-Üretici iş parçacığı arayüzü.
 *
 *  - Tüketici (A>C1)          : Tampondan veri alır, işler.
 *  - Tüketici-üretici (B>C3>A): Aldığı veriyi işleyip başka bir tampona ekler.
 *  - Kilitlenme modu (Deney 3): Tüketici-üretici iki tamponun kilidini iç içe alır;
 *    A>C>B ile B>C>A kilitleri zıt sırada istediği için döngüsel bekleme oluşur.
 */

#ifndef CONSUMER_H
#define CONSUMER_H

#include "buffer.h"

/** @brief Bir tüketici iş parçacığının çalışma parametreleri. */
typedef struct {
    WorkerContext ctx;             /* Kimlik, izleyici ve ölçüm bilgileri */
    const ThreadConfig *config;    /* İş parçacığının yapılandırması */
    BoundedBuffer *input_buffer;   /* Verinin alınacağı tampon */
    BoundedBuffer *output_buffer;  /* Tüketici-üretici için hedef tampon (yoksa NULL) */
    atomic_bool *running;          /* Çalışmaya devam bayrağı */
    bool deadlock_mode;            /* Deney 3: kilitleri zıt sırada iç içe al */
} ConsumerArgs;

/**
 * @brief Tüketici iş parçacığının ana fonksiyonu.
 * @param arg ConsumerArgs* türünde işaretçi.
 */
void *consumer_thread_func(void *arg);

#endif /* CONSUMER_H */
