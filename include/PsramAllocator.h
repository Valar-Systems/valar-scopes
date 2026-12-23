#pragma once
// PsramAllocator.h -- a std::vector allocator that asks for PSRAM, whatever the size of the request.
//
// WHY. malloc() here serves any request of 4,096 B or less from fast (internal) memory first (ALWAYSINTERNAL), so a list
// that is reserved once and kept takes fast memory for good when it is small and none when it is large. The radar's badge
// lists were six such blocks, about 12.8 KB of the 1.28's fast memory. A list that is not on a time-critical or DMA path
// takes this allocator and leaves the fast memory to what needs it.
//
// With no PSRAM block to be had it takes any memory, as std::allocator would. With none at all it aborts, which is what a
// failed vector growth does in this build (no exceptions).
#include <esp_heap_caps.h>
#include <stddef.h>
#include <stdlib.h>

template <typename T>
struct PsramAllocator
{
    typedef T value_type;
    PsramAllocator() = default;
    template <typename U> PsramAllocator(const PsramAllocator<U>&) {}

    T* allocate(size_t n)
    {
        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p == nullptr) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);
        if (p == nullptr) abort();
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) { heap_caps_free(p); }
};
template <typename T, typename U> bool operator==(const PsramAllocator<T>&, const PsramAllocator<U>&) { return true; }
template <typename T, typename U> bool operator!=(const PsramAllocator<T>&, const PsramAllocator<U>&) { return false; }
