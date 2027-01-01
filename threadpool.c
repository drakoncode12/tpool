// threadpool.c - реализация ThreadPool (см. threadpool.h).
//
// Очередь - классический ограниченный буфер для producer/consumer на двух
// семафорах (идея известная, не моя придумка, но реализация с нуля под эту
// задачу):
//   semItems - сколько задач ждут обработки (0..capacity). Воркер спит на
//              нём, пока нечего делать.
//   semSlots - сколько свободных мест в очереди (capacity..0). Submit спит
//              на нём, если очередь забита - это и есть backpressure.
// Сам массив очереди и индексы head/tail защищены отдельной CRITICAL_SECTION,
// семафоры считают "сколько", секция защищает "что именно" - обычное
// разделение труда для такой схемы.
//
// Остановка: когда TP_Destroy просит закончить, в очередь с чёрного хода
// (EnqueueRaw, в обход проверки "пул закрывается") кладётся ровно
// threadCount "ядовитых пилюль" - задач с fn == NULL. Каждый воркер, вынув
// такую задачу, выходит из цикла. Пилюли встают в конец очереди за уже
// поставленными задачами, поэтому все обычные задачи успевают отработать
// первыми.

#define _CRT_SECURE_NO_WARNINGS
#include "threadpool.h"
#include <stdlib.h>

typedef struct {
    TP_TaskFn fn;   // NULL = "ядовитая пилюля", сигнал воркеру остановиться
    void* ctx;
} Task;

struct ThreadPool {
    Task* queue;
    int capacity;
    int head, tail, count;     // count не обязателен для логики (есть семафоры),
                                // но нужен отладчику смотреть на живую очередь
    CRITICAL_SECTION cs;

    HANDLE semItems;
    HANDLE semSlots;

    HANDLE* threads;
    int threadCount;

    volatile LONG shuttingDown; // читается/пишется через Interlocked*
};

// Положить задачу в очередь, не спрашивая shuttingDown - пользуется и
// TP_Submit (после своей проверки), и TP_Destroy (чтобы протолкнуть пилюли
// уже после того, как флаг остановки выставлен).
static void EnqueueRaw(ThreadPool* tp, TP_TaskFn fn, void* ctx) {
    WaitForSingleObject(tp->semSlots, INFINITE);

    EnterCriticalSection(&tp->cs);
    tp->queue[tp->tail].fn = fn;
    tp->queue[tp->tail].ctx = ctx;
    tp->tail = (tp->tail + 1) % tp->capacity;
    tp->count++;
    LeaveCriticalSection(&tp->cs);

    ReleaseSemaphore(tp->semItems, 1, NULL);
}

static DWORD WINAPI WorkerProc(LPVOID arg) {
    ThreadPool* tp = (ThreadPool*)arg;

    for (;;) {
        Task task;

        WaitForSingleObject(tp->semItems, INFINITE);

        EnterCriticalSection(&tp->cs);
        task = tp->queue[tp->head];
        tp->head = (tp->head + 1) % tp->capacity;
        tp->count--;
        LeaveCriticalSection(&tp->cs);

        ReleaseSemaphore(tp->semSlots, 1, NULL); // место в очереди освободилось

        if (task.fn == NULL)
            break;  // ядовитая пилюля - хватит

        task.fn(task.ctx);
    }

    return 0;
}

ThreadPool* TP_Create(int threadCount, int queueCapacity) {
    ThreadPool* tp;
    int i;

    if (threadCount <= 0 || queueCapacity <= 0)
        return NULL;

    tp = (ThreadPool*)calloc(1, sizeof(ThreadPool));
    if (tp == NULL)
        return NULL;

    tp->queue = (Task*)calloc((size_t)queueCapacity, sizeof(Task));
    tp->threads = (HANDLE*)calloc((size_t)threadCount, sizeof(HANDLE));
    if (tp->queue == NULL || tp->threads == NULL) {
        free(tp->queue);
        free(tp->threads);
        free(tp);
        return NULL;
    }

    tp->capacity = queueCapacity;
    tp->threadCount = threadCount;
    tp->shuttingDown = 0;

    InitializeCriticalSection(&tp->cs);
    tp->semItems = CreateSemaphore(NULL, 0, queueCapacity, NULL);
    tp->semSlots = CreateSemaphore(NULL, queueCapacity, queueCapacity, NULL);

    for (i = 0; i < threadCount; i++) {
        tp->threads[i] = CreateThread(NULL, 0, WorkerProc, tp, 0, NULL);
    }

    return tp;
}

BOOL TP_Submit(ThreadPool* tp, TP_TaskFn fn, void* ctx) {
    if (InterlockedCompareExchange(&tp->shuttingDown, 0, 0) != 0)
        return FALSE; // пул уже останавливается, новых задач не берём

    EnqueueRaw(tp, fn, ctx);
    return TRUE;
}

void TP_Destroy(ThreadPool* tp) {
    int i;

    if (tp == NULL)
        return;

    InterlockedExchange(&tp->shuttingDown, 1);

    // Ровно по одной пилюле на каждый поток - тогда каждый воркер получит
    // свою и выйдет, ни один не останется спать вечно, и ни один не получит
    // лишней (очередь FIFO, пилюли не перегоняют друг друга).
    for (i = 0; i < tp->threadCount; i++)
        EnqueueRaw(tp, NULL, NULL);

    WaitForMultipleObjects(tp->threadCount, tp->threads, TRUE, INFINITE);

    for (i = 0; i < tp->threadCount; i++)
        CloseHandle(tp->threads[i]);

    DeleteCriticalSection(&tp->cs);
    CloseHandle(tp->semItems);
    CloseHandle(tp->semSlots);

    free(tp->threads);
    free(tp->queue);
    free(tp);
}
