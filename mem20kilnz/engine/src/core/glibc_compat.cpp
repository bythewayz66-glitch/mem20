// glibc C23 symbol compat shim (v4.5 slice 7 CI fix, Dec 11, 2026).
//
// The vendored Alembic/HDF5 static libraries under
// third_party/alembic were built by vcpkg on a host with
// glibc >= 2.38. Since glibc 2.38, the C headers redirect
// sscanf/strtol/strtoll/strtoul/strtoull to __isoc23_* variants
// (C23 semantics), so the static libs carry undefined references
// to __isoc23_sscanf, __isoc23_strtol, __isoc23_strtoll,
// __isoc23_strtoul and __isoc23_strtoull. Linking kiln on
// glibc 2.35 (ubuntu-22.04, our manylinux_2_35 floor) therefore
// failed in CI run 48942810953 with undefined references to
// those symbols, even though the same link succeeds on the
// glibc 2.39 build host.
//
// The C23 difference for these functions is narrow: scanf gains
// %b (binary) conversion, and the strto* family parses a 0b/0B
// prefix when base is 0 or 2. HDF5/Alembic predate C23 and use
// neither (their format strings and number parsing are classic
// C), so forwarding to the classic libc functions is behaviour-
// preserving for every call that can reach these symbols.
//
// The definitions are weak: where libc provides the real
// __isoc23_* symbols (glibc >= 2.38 at runtime), a wheel built
// on old glibc still forwards correctly, and the shim never
// causes a duplicate-symbol clash. The shim is only compiled
// when building against glibc < 2.38 (or when
// KILNZ_FORCE_GLIBC_COMPAT is defined, which exists so the shim
// itself can be compile- and link-tested on newer hosts).
//
// Classic symbols are reached through asm labels because on
// glibc >= 2.38 hosts the headers redirect plain strtol/sscanf
// references back to __isoc23_*, which would make the shim call
// itself.

#include <cstdarg>
#include <cstddef>

#if defined(__linux__) && defined(__GLIBC__) && \
    (!__GLIBC_PREREQ(2, 38) || defined(KILNZ_FORCE_GLIBC_COMPAT))

namespace {

// Classic libc entry points, named directly so header redirects
// cannot rewrite them.
extern "C" {
int kilnz_classic_vsscanf(const char* str, const char* format,
                          std::va_list ap) __asm__("vsscanf");
long kilnz_classic_strtol(const char* nptr, char** endptr,
                          int base) __asm__("strtol");
long long kilnz_classic_strtoll(const char* nptr, char** endptr,
                                int base) __asm__("strtoll");
unsigned long kilnz_classic_strtoul(const char* nptr, char** endptr,
                                    int base) __asm__("strtoul");
unsigned long long kilnz_classic_strtoull(const char* nptr,
                                          char** endptr,
                                          int base) __asm__("strtoull");
}  // extern "C"

}  // namespace

extern "C" {

__attribute__((weak)) int __isoc23_sscanf(const char* str,
                                          const char* format, ...) {
  std::va_list ap;
  va_start(ap, format);
  const int result = kilnz_classic_vsscanf(str, format, ap);
  va_end(ap);
  return result;
}

__attribute__((weak)) long __isoc23_strtol(const char* nptr,
                                           char** endptr, int base) {
  return kilnz_classic_strtol(nptr, endptr, base);
}

__attribute__((weak)) long long __isoc23_strtoll(const char* nptr,
                                                 char** endptr,
                                                 int base) {
  return kilnz_classic_strtoll(nptr, endptr, base);
}

__attribute__((weak)) unsigned long __isoc23_strtoul(const char* nptr,
                                                     char** endptr,
                                                     int base) {
  return kilnz_classic_strtoul(nptr, endptr, base);
}

__attribute__((weak)) unsigned long long __isoc23_strtoull(
    const char* nptr, char** endptr, int base) {
  return kilnz_classic_strtoull(nptr, endptr, base);
}

}  // extern "C"

#endif  // glibc < 2.38 or forced
