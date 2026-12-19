// assert.h — the library's. Deliberately without #pragma once: C has assert follow NDEBUG at each inclusion.

#undef assert

#ifdef NDEBUG
#   define assert(...) ((void)0)
#else
[[noreturn]] void NcLibcAssertFailed(const char* _expression, const char* _file, int _line);
#   define assert(...) ((__VA_ARGS__) ? (void)0 : NcLibcAssertFailed(#__VA_ARGS__, __FILE__, __LINE__))
#endif
