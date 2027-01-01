// Minimal Ninja platform hooks, not a replacement for libc++ or numeric libc.
#include <__verbose_abort>
#include <stddef.h>
_LIBCPP_BEGIN_NAMESPACE_STD
_LIBCPP_BEGIN_EXPLICIT_ABI_ANNOTATIONS
[[noreturn]] void __libcpp_verbose_abort(const char *, ...) noexcept {
    __builtin_trap(); // Fail closed until the hosted logging/termination service exists.
}
_LIBCPP_END_EXPLICIT_ABI_ANNOTATIONS
_LIBCPP_END_NAMESPACE_STD
extern "C" void *memchr(const void *data, int value, size_t count) {
    auto p = static_cast<const unsigned char *>(data);
    for (size_t i = 0; i < count; ++i) {
        if (p[i] == static_cast<unsigned char>(value))
            return const_cast<unsigned char *>(p + i);
    }
    return nullptr;
}
