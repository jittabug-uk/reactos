/* Native C++ allocation ABI for the no-exceptions trusted process.
 * No allocator exceptions, exception unwinder, RTTI or hosted libstdc++. */
#include <new>
#include <stdlib.h>
#include <errno.h>
#include "user-abi.h"
namespace std { const nothrow_t nothrow{}; }
namespace {
void *required(void *p){if(!p)__builtin_trap();return p;}
void *aligned(size_t n,std::align_val_t value){
    size_t align=static_cast<size_t>(value);
    if(!align||(align&(align-1))||align>NINJA_ABI_PAGE_SIZE){errno=EINVAL;return nullptr;}
    // Slabs are aligned by their size class (up to 512); larger alignment
    // must use a page run. Request >1024 bytes for the page-run route.
    if(align>512&&n<=1024)n=1025;
    if(n<align)n=align;
    return malloc(n);
}
}
void *operator new(size_t n){return required(malloc(n));}
void *operator new[](size_t n){return required(malloc(n));}
void *operator new(size_t n,const std::nothrow_t&) noexcept{return malloc(n);}
void *operator new[](size_t n,const std::nothrow_t&) noexcept{return malloc(n);}
void *operator new(size_t n,std::align_val_t a){return required(aligned(n,a));}
void *operator new[](size_t n,std::align_val_t a){return required(aligned(n,a));}
void *operator new(size_t n,std::align_val_t a,const std::nothrow_t&) noexcept{return aligned(n,a);}
void *operator new[](size_t n,std::align_val_t a,const std::nothrow_t&) noexcept{return aligned(n,a);}
void operator delete(void *p) noexcept{free(p);}
void operator delete[](void *p) noexcept{free(p);}
void operator delete(void *p,size_t) noexcept{free(p);}
void operator delete[](void *p,size_t) noexcept{free(p);}
void operator delete(void *p,std::align_val_t) noexcept{free(p);}
void operator delete[](void *p,std::align_val_t) noexcept{free(p);}
void operator delete(void *p,size_t,std::align_val_t) noexcept{free(p);}
void operator delete[](void *p,size_t,std::align_val_t) noexcept{free(p);}
void operator delete(void *p,const std::nothrow_t&) noexcept{free(p);}
void operator delete[](void *p,const std::nothrow_t&) noexcept{free(p);}
void operator delete(void *p,std::align_val_t,const std::nothrow_t&) noexcept{free(p);}
void operator delete[](void *p,std::align_val_t,const std::nothrow_t&) noexcept{free(p);}
