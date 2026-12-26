/**
 * @file producer.h
 * @brief Üretici (Producer) iş parçacığı arayüzü.
 */

#ifndef PRODUCER_H
#define PRODUCER_H

#include "buffer.h"

/** @brief Üretilen değerlerde iş parçacıklarını ayıran çarpan (P1: 1000001, 1000002, ...). */
#define ITEM_ID_BASE 1000000

/** @brief Bir üretici iş parçacığının çalışma parametreleri. */
typedef struct {
    WorkerContext ctx;             /* Kimlik, izleyici ve ölçüm bilgileri */
    const ThreadConfig *config;    /* İş parçacığının yapılandırması */
    BoundedBuffer *output_buffer;  /* Üretilen öğelerin ekleneceği tampon */
    atomic_bool *running;          /* Çalışmaya devam bayrağı */
} ProducerArgs;

/**
 * @brief Üretici iş parçacığının ana fonksiyonu.
 * @param arg ProducerArgs* türünde işaretçi.
 */
void *producer_thread_func(void *arg);

#endif /* PRODUCER_H */
