/* C floating environment type facade for the upstream LLVM libc overlay.
 * All constants and layouts come from the pinned LLVM libc source tree.
 * Do not advertise fenv functions until those original objects are linked.
 */
#ifndef NINJA_LIBCXX_OVERLAY_FENV_H
#define NINJA_LIBCXX_OVERLAY_FENV_H
#include <llvm-libc-types/fenv_t.h>
#include <llvm-libc-types/fexcept_t.h>
#include <llvm-libc-macros/fenv-macros.h>
#endif
