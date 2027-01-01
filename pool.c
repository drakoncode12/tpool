// pool.c - реализация MemPool (см. pool.h).

#define _CRT_SECURE_NO_WARNINGS
#include "pool.h"
#include <stdlib.h>

struct MemPool {
    HANDLE heap;            // отдельная куча под память блоков
    unsigned char* base;    // начало массива блоков
    size_t blockSize;       // реальный размер блока (после округления)
    size_t blockCount;
    void* freeHead;         // голова списка свободных блоков, или NULL
    size_t freeLeft;        // для MemPoolFreeCount (статистика, не для логики)
    CRITICAL_SECTION cs;
};

// Округлить размер блока вверх: минимум sizeof(void*) (нужно место под
// указатель free-list, пока блок свободен) и кратно sizeof(void*)
// (чтобы указатель внутри блока не оказался невыровненным).
static size_t RoundBlockSize(size_t size) {
    if (size < sizeof(void*))
        size = sizeof(void*);
    return (size + (sizeof(void*) - 1)) & ~(sizeof(void*) - 1);
}

MemPool* MemPoolCreate(size_t blockSize, size_t blockCount) {
    MemPool* pool;
    size_t realSize;
    size_t i;

    if (blockCount == 0)
        return NULL;

    realSize = RoundBlockSize(blockSize);

    // MemPool и сам managed malloc'ом процесса - это маленькая структура,
    // не имеет смысла заводить под неё отдельную кучу.
    pool = (MemPool*)malloc(sizeof(MemPool));
    if (pool == NULL)
        return NULL;

    // А вот сами блоки - в своей куче. HEAP_NO_SERIALIZE: куча обслуживает
    // только этот пул, и доступ к ней уже защищён своей CRITICAL_SECTION -
    // встроенная блокировка кучи была бы лишней второй блокировкой.
    pool->heap = HeapCreate(HEAP_NO_SERIALIZE, realSize * blockCount, 0);
    if (pool->heap == NULL) {
        free(pool);
        return NULL;
    }

    pool->base = (unsigned char*)HeapAlloc(pool->heap, 0, realSize * blockCount);
    if (pool->base == NULL) {
        HeapDestroy(pool->heap);
        free(pool);
        return NULL;
    }

    pool->blockSize = realSize;
    pool->blockCount = blockCount;
    pool->freeLeft = blockCount;

    // Собрать free-list: каждый блок хранит в первых sizeof(void*) байтах
    // указатель на следующий свободный блок, последний - NULL.
    for (i = 0; i < blockCount; i++) {
        unsigned char* block = pool->base + i * realSize;
        void* next = (i + 1 < blockCount) ? (pool->base + (i + 1) * realSize) : NULL;
        *(void**)block = next;
    }
    pool->freeHead = pool->base;

    InitializeCriticalSection(&pool->cs);
    return pool;
}

void* MemPoolAlloc(MemPool* pool) {
    void* block;

    EnterCriticalSection(&pool->cs);

    block = pool->freeHead;
    if (block != NULL) {
        pool->freeHead = *(void**)block;   // снять голову списка
        pool->freeLeft--;
    }

    LeaveCriticalSection(&pool->cs);

    if (block != NULL)
        ZeroMemory(block, pool->blockSize); // отдаём вызывающему чистую память
        // (до этой строки в первых sizeof(void*) байтах ещё лежал указатель
        // на следующий свободный блок - зануляем уже после того, как он не
        // нужен, чтобы не трогать критическую секцию лишний раз)

    return block;
}

void MemPoolFree(MemPool* pool, void* ptr) {
    if (ptr == NULL)
        return;

    EnterCriticalSection(&pool->cs);

    *(void**)ptr = pool->freeHead;  // вернуть блок в голову списка - O(1)
    pool->freeHead = ptr;
    pool->freeLeft++;

    LeaveCriticalSection(&pool->cs);
}

size_t MemPoolFreeCount(MemPool* pool) {
    size_t n;
    EnterCriticalSection(&pool->cs);
    n = pool->freeLeft;
    LeaveCriticalSection(&pool->cs);
    return n;
}

void MemPoolDestroy(MemPool* pool) {
    if (pool == NULL)
        return;
    DeleteCriticalSection(&pool->cs);
    HeapDestroy(pool->heap);
    free(pool);
}
