// Host render: FreeRTOS tasks as cooperative ucontext coroutines. A line-for-line port of
// tools/web-renderer/web/web_rtos.cpp (Emscripten fibers there): the firmware's fetch and enrich task loops run
// unmodified, a blocking call swaps back to the frame loop, and rtos_run_ready_tasks() resumes each task whose
// wait is over. Time is the harness's virtual clock (host_platform.cpp), so a run is the same every time.
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <ucontext.h>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "host_harness.h"

struct rtos_queue {
    UBaseType_t length, itemSize;
    std::deque<std::vector<uint8_t>> items;
};

struct rtos_task {
    std::string name;
    TaskFunction_t fn;
    void* arg;
    ucontext_t ctx;
    void* stack;
    bool started = false, finished = false;
    rtos_queue* waitQueue = nullptr;
    double wakeAtMs = 0;
};

static ucontext_t g_main;
static std::vector<rtos_task*> g_tasks;
static rtos_task* g_current = nullptr;     // null = the frame loop

static constexpr size_t TASK_STACK = 1024 * 1024;

TickType_t xTaskGetTickCount() { return (TickType_t)host::NowMs(); }

static rtos_task* g_entering = nullptr;
static void taskEntry()
{
    rtos_task* t = g_entering;
    t->fn(t->arg);
    t->finished = true;
    for (;;) swapcontext(&t->ctx, &g_main);
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t, void* arg, UBaseType_t,
                                   TaskHandle_t* handle, BaseType_t)
{
    rtos_task* t = new rtos_task();
    t->name = name ? name : "task";
    t->fn = fn;
    t->arg = arg;
    t->stack = std::aligned_alloc(16, TASK_STACK);
    if (!t->stack) std::abort();
    getcontext(&t->ctx);
    t->ctx.uc_stack.ss_sp = t->stack;
    t->ctx.uc_stack.ss_size = TASK_STACK;
    t->ctx.uc_link = nullptr;
    makecontext(&t->ctx, taskEntry, 0);
    g_tasks.push_back(t);
    if (handle) *handle = t;
    return pdPASS;
}

static void yieldToLoop()
{
    rtos_task* t = g_current;
    if (!t) return;
    swapcontext(&t->ctx, &g_main);
}

void vTaskDelay(TickType_t ticks)
{
    if (!g_current) return;
    g_current->wakeAtMs = host::NowMs() + ticks;
    yieldToLoop();
}
void vTaskDelete(TaskHandle_t t)
{
    if (!t) t = g_current;
    if (t) t->finished = true;
    if (t && t == g_current) yieldToLoop();
}
TaskHandle_t xTaskGetCurrentTaskHandle() { return g_current; }

void rtos_run_ready_tasks()
{
    for (int pass = 0; pass < 8; pass++) {
        bool ran = false;
        for (rtos_task* t : g_tasks) {
            if (t->finished) continue;
            const double now = host::NowMs();
            const bool ready = !t->started || (t->waitQueue ? !t->waitQueue->items.empty() : now >= t->wakeAtMs);
            if (!ready) continue;
            g_current = t;
            if (!t->started) {
                t->started = true;
                g_entering = t;
            }
            swapcontext(&g_main, &t->ctx);
            g_current = nullptr;
            ran = true;
        }
        if (!ran) break;
    }
}

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t itemSize)
{
    rtos_queue* q = new rtos_queue();
    q->length = length;
    q->itemSize = itemSize;
    return q;
}
BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t)
{
    if (!q || q->items.size() >= q->length) return pdFALSE;
    const uint8_t* p = static_cast<const uint8_t*>(item);
    q->items.emplace_back(p, p + q->itemSize);
    return pdTRUE;
}
BaseType_t xQueueOverwrite(QueueHandle_t q, const void* item)
{
    if (!q) return pdFALSE;
    q->items.clear();
    return xQueueSend(q, item, 0);
}
BaseType_t xQueueReceive(QueueHandle_t q, void* item, TickType_t wait)
{
    if (!q) return pdFALSE;
    const double deadline = host::NowMs() + (wait == portMAX_DELAY ? 1e18 : (double)wait);
    while (q->items.empty()) {
        if (wait == 0 || !g_current) return pdFALSE;
        g_current->waitQueue = q;
        g_current->wakeAtMs = deadline;
        yieldToLoop();
        g_current->waitQueue = nullptr;
        if (q->items.empty() && host::NowMs() >= deadline) return pdFALSE;
    }
    std::memcpy(item, q->items.front().data(), q->itemSize);
    q->items.pop_front();
    return pdTRUE;
}
BaseType_t xQueuePeek(QueueHandle_t q, void* item, TickType_t)
{
    if (!q || q->items.empty()) return pdFALSE;
    std::memcpy(item, q->items.front().data(), q->itemSize);
    return pdTRUE;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { return q ? (UBaseType_t)q->items.size() : 0; }
void vQueueDelete(QueueHandle_t q) { delete q; }
BaseType_t xQueueReset(QueueHandle_t q) { if (q) q->items.clear(); return pdPASS; }
