#include "platform/switch/memory.hpp"

#include "core/util/memory.hpp"

#include <malloc.h>
#include <switch.h>

#include <cstddef>

// libnx's heap bounds, set by `__libnx_initheap` before main.
extern "C" {
extern char* fake_heap_start;
extern char* fake_heap_end;
// newlib's, undeclared under -std=c++17.
void* sbrk(std::ptrdiff_t increment);
}

namespace mc::nx {

usize heapTotalBytes()
{
    return fake_heap_end > fake_heap_start ? usize(fake_heap_end - fake_heap_start) : 0;
}

usize heapFreeBytes()
{
    const char* top = static_cast<const char*>(sbrk(0));
    const usize unbroken = (top != nullptr && fake_heap_end > top) ? usize(fake_heap_end - top) : 0;
    // `fordblks` is an int in newlib; a heap under 4 GB fits an unsigned.
    const struct mallinfo info = ::mallinfo();
    return unbroken + usize(unsigned(info.fordblks));
}

bool isAppletMode()
{
    const AppletType type = appletGetAppletType();
    return type != AppletType_Application && type != AppletType_SystemApplication;
}

void installHeapQuery()
{
    setHeapFreeQuery(&heapFreeBytes);
}

}  // namespace mc::nx
