/* Platform assertion hook. Keep upstream libc assertions enabled and fail
 * closed in the current freestanding environment; no host libc required.
 */
#undef assert
#ifdef NDEBUG
#define assert(...) ((void)0)
#else
#define assert(...) ((__VA_ARGS__) ? (void)0 : __builtin_trap())
#endif
