// test_pools.c - проверка pool.c + threadpool.c вместе: много потоков
// одновременно берут и возвращают блоки одного и того же MemPool через
// задачи тредпула. Если где-то гонка - оно либо упадёт, либо в конце
// MemPoolFreeCount() не сойдётся с тем, что было вначале.

#define _CRT_SECURE_NO_WARNINGS
#include "pool.h"
#include "threadpool.h"
#include <stdio.h>
#include <string.h>

#define POOL_BLOCKS   64
#define TASK_COUNT    20000
#define WORKER_THREADS 8

static MemPool* g_pool;
static volatile LONG g_done;       // сколько задач завершилось
static volatile LONG g_allocFails; // сколько раз пул был временно исчерпан
                                    // (не ошибка сама по себе - проверяем,
                                    // что программа это просто переживает)

static void Task_TouchBlock(void* ctx) {
    int id = (int)(INT_PTR)ctx;
    void* block = MemPoolAlloc(g_pool);

    if (block == NULL) {
        InterlockedIncrement(&g_allocFails);
    } else {
        // Пишем и читаем блок - если пул кому-то ещё отдал бы тот же адрес
        // одновременно, здесь бы полезли гонки и вылезла бы порча данных.
        memset(block, (id & 0xFF), 16);
        Sleep(0); // отдать квант, повысить шанс словить гонку, если она есть
        MemPoolFree(g_pool, block);
    }

    InterlockedIncrement(&g_done);
}

int main(void) {
    ThreadPool* tp;
    size_t freeBefore, freeAfter;
    int i;

    printf("Создаю пул на %d блоков и тредпул на %d потоков...\n",
           POOL_BLOCKS, WORKER_THREADS);

    g_pool = MemPoolCreate(32, POOL_BLOCKS);
    if (g_pool == NULL) { printf("MemPoolCreate failed\n"); return 1; }

    freeBefore = MemPoolFreeCount(g_pool);

    tp = TP_Create(WORKER_THREADS, 256);
    if (tp == NULL) { printf("TP_Create failed\n"); return 1; }

    printf("Ставлю %d задач...\n", TASK_COUNT);
    for (i = 0; i < TASK_COUNT; i++)
        TP_Submit(tp, Task_TouchBlock, (void*)(INT_PTR)i);

    printf("Жду завершения (TP_Destroy дождётся очереди)...\n");
    TP_Destroy(tp);

    freeAfter = MemPoolFreeCount(g_pool);

    printf("Задач выполнено: %ld из %d\n", g_done, TASK_COUNT);
    printf("Временных отказов пула (alloc fail): %ld\n", g_allocFails);
    printf("Свободных блоков: было %zu, стало %zu (%s)\n",
           freeBefore, freeAfter, (freeBefore == freeAfter) ? "СОШЛОСЬ" : "!!! УТЕЧКА !!!");

    MemPoolDestroy(g_pool);

    if ((LONG)g_done != TASK_COUNT || freeBefore != freeAfter) {
        printf("ПРОВАЛ\n");
        return 1;
    }
    printf("OK\n");
    return 0;
}
