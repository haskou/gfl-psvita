#include "runtime_log.h"
#ifdef GFLVN_VITA
#include <psp2/kernel/sysmem.h>
#include <malloc.h>

// Strong C globals read by VitaSDK/newlib at process startup. MAIN allocations
// outside malloc (native services, mappings, stacks) still need their own budget.
extern "C" {
__attribute__((used)) unsigned int _newlib_heap_size_user = 320u * 1024u * 1024u;
__attribute__((used)) unsigned int sceLibcHeapSize = 4u * 1024u * 1024u;
__attribute__((used)) unsigned int sceUserMainThreadStackSize = 2u * 1024u * 1024u;
}
#endif

void logVitaMemory() {
#ifdef GFLVN_VITA
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof(info);
    const int result = sceKernelGetFreeMemorySize(&info);
    const auto heap = mallinfo();
    gflvnlog::Line("INFO") << "MEMORY ATTRIBUTE2=0x0C requested_extra=109MiB newlib_heap_bytes="
        << _newlib_heap_size_user << " sony_heap_bytes=" << sceLibcHeapSize
        << " main_stack_bytes=" << sceUserMainThreadStackSize << " heap_used_bytes=" << heap.uordblks
        << " free_query_result=" << result << " free_main_bytes=" << info.size_user
        << " free_cdram_bytes=" << info.size_cdram << " free_phycont_bytes=" << info.size_phycont;
#else
    gflvnlog::write("INFO", "MEMORY desktop: Vita enlarged MAIN budget is not emulated");
#endif
}
