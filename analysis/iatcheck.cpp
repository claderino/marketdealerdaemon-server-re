// Load the rebuilt image and report which IAT slots were resolved by the loader.
// An unresolved slot still holds  fileValue + (loadedBase - preferredBase).
#include <windows.h>
#include <cstdio>
#include <cstdint>
int main(int argc, char** argv) {
    FILE* f;
    static unsigned char file[0x80000];          // sections are stored at file offset == RVA
    memset(file, 0, sizeof(file));
    size_t n = 0;
    if (!fopen_s(&f, argv[1], "rb")) { n = fread(file, 1, sizeof(file), f); fclose(f); }
    if (n < 0x5F770) { printf("file too short\n"); return 2; }
    unsigned long e = *(unsigned long*)(file + 0x3C);
    uint64_t preferred = *(uint64_t*)(file + e + 24 + 24);
    HMODULE base = LoadLibraryExA(argv[1], NULL, 0);
    if (!base) { printf("load failed %lu\n", GetLastError()); return 1; }
    unsigned char* b = (unsigned char*)base;
    uint64_t delta = (uint64_t)base - preferred;
    printf("base %p preferred %016llx delta %016llx\n", base, preferred, delta);
    int unresolved = 0, total = 0;
    for (unsigned rva = 0x5F000; rva < 0x5F770; rva += 8) {
        uint64_t v = *(uint64_t*)(b + rva);
        uint64_t fv = *(uint64_t*)(file + rva);
        if (!fv) continue;
        ++total;
        if (v == fv + delta) { ++unresolved; if (unresolved <= 12) printf("  UNRESOLVED slot %05X = %016llx\n", rva, v); }
    }
    printf("slots %d, unresolved: %d\n", total, unresolved);
    for (unsigned rva = 0x5F4F8; rva <= 0x5F508; rva += 8) printf("  %05X: %016llx\n", rva, *(uint64_t*)(b + rva));
    return 0;
}
