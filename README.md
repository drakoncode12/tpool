# TPOOL

Пул памяти фиксированных блоков и тредпул для Windows, написанные с нуля
на чистом C + WinAPI, без сторонних библиотек. Учебный проект: цель —
разобраться, как это устроено внутри, а не просто взять готовое
(в WinAPI уже есть два встроенных тредпула — `QueueUserWorkItem` и,
начиная с Vista, полноценный Thread Pool API вроде `CreateThreadpool`).

## pool.c / pool.h — пул блоков фиксированного размера

- Классический intrusive free-list: у свободного блока его же память
  используется под указатель на следующий свободный блок. Поэтому не
  нужен отдельный массив флагов "занято/свободно" — `alloc`/`free`
  работают за O(1), а не линейным перебором всех блоков.
- Потокобезопасно (`CRITICAL_SECTION`), память — в отдельной куче
  (`HeapCreate(HEAP_NO_SERIALIZE, ...)`: встроенная блокировка кучи не
  нужна, раз есть своя секция).
- `MemPoolAlloc` возвращает обнулённую память; `MemPoolAlloc` возвращает
  `NULL`, если пул исчерпан — это нормальный сигнал, не ошибка.

```c
MemPool* p = MemPoolCreate(64 /* байт на блок */, 256 /* блоков */);
void* block = MemPoolAlloc(p);
// ...
MemPoolFree(p, block);
MemPoolDestroy(p);
```

## threadpool.c / threadpool.h — тредпул

- Фиксированное число постоянных рабочих потоков.
- Очередь задач — кольцевой буфер **ограниченного** размера на двух
  семафорах (сколько задач ждёт / сколько свободных мест). Если очередь
  заполнена, `TP_Submit` ждёт освобождения места (backpressure), а не
  молча переполняет память.
- Корректная остановка: `TP_Destroy` рассылает по одной "ядовитой пилюле"
  на каждый поток, дожидается, пока все уже поставленные в очередь задачи
  доработают, и только потом закрывает потоки.

```c
ThreadPool* tp = TP_Create(8 /* потоков */, 256 /* размер очереди */);
TP_Submit(tp, MyTask, myCtx);
TP_Destroy(tp); // дождётся очереди и всех потоков
```

## Сборка и тест

```
build.cmd
```

соберёт `test_pools.exe` — стресс-тест: несколько потоков тредпула массово
берут/пишут/возвращают блоки одного и того же пула и проверяют, что
количество свободных блоков до и после совпадает (то есть нет ни утечек,
ни гонок).

## Чего тут нет

Оба компонента рассчитаны на один фиксированный размер (блока / числа
потоков) при создании — без динамического роста. Для реальной нагрузки
с неизвестным заранее объёмом лучше WinAPI Thread Pool API
(`CreateThreadpool` и компания) — он умеет сам менять число потоков,
таймеры, ожидание хэндлов и асинхронный I/O. Здесь же цель была понять,
как это устроено изнутри.

---

# TPOOL (English)

A fixed-block memory pool and a thread pool for Windows, written from
scratch in plain C + WinAPI, no third-party libraries. A learning
project: the goal was to understand how this works under the hood, not
just to reach for the ready-made thing (WinAPI already ships two
built-in thread pools — `QueueUserWorkItem`, and, since Vista, the full
Thread Pool API such as `CreateThreadpool`).

## pool.c / pool.h — fixed-size block pool

- A classic intrusive free-list: a free block's own memory holds a
  pointer to the next free block, so there's no separate busy/free flag
  array — `alloc`/`free` are O(1) instead of scanning every block.
- Thread-safe (`CRITICAL_SECTION`), memory lives in its own heap
  (`HeapCreate(HEAP_NO_SERIALIZE, ...)` — the heap's own lock is skipped
  since there's already a dedicated critical section).
- `MemPoolAlloc` returns zeroed memory; it returns `NULL` when the pool
  is exhausted — a normal signal, not an error.

## threadpool.c / threadpool.h — thread pool

- A fixed number of persistent worker threads.
- A **bounded** ring-buffer task queue guarded by two semaphores (items
  waiting / free slots). If the queue is full, `TP_Submit` blocks
  (backpressure) instead of silently overflowing.
- Clean shutdown: `TP_Destroy` sends one "poison pill" per thread, waits
  for all already-queued tasks to finish, then joins the threads.

## Building & testing

Run `build.cmd` to build `test_pools.exe` — a stress test where several
threads hammer the same pool's `alloc`/`free` concurrently and check that
the free-block count matches before and after (no leaks, no races).

## What's not here

Both components use a fixed size (block size / thread count) chosen at
creation time, with no dynamic growth. For real-world workloads with
unknown load, the WinAPI Thread Pool API (`CreateThreadpool` & friends)
is the better choice — it can grow/shrink threads itself, and supports
timers, wait objects and async I/O. The point here was to understand the
internals.

## License

MIT — see [LICENSE](LICENSE).

## Credits

Written by [drakoncode12](https://github.com/drakoncode12) together with
[Claude](https://claude.com/claude-code) (Anthropic): the design
decisions and testing are human-directed, most of the C implementation
was written by Claude. See `git log` for co-authorship on commits.
