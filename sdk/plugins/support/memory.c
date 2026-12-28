/* The compiler calls these for copies and clears it does not write out itself. Linked only when it does. */
#include <stddef.h>
#include <stdint.h>

typedef struct { uint64_t word[8]; } __attribute__((packed, may_alias)) Block; /* At any address. */

void *memcpy(void *restrict to, const void *restrict from, size_t size) {
    uint8_t *d = to;
    const uint8_t *s = from;
    for (; size >= sizeof(Block); size -= sizeof(Block), d += sizeof(Block), s += sizeof(Block)) {
        Block *const out = (Block *)d;
        const Block *const in = (const Block *)s;
        out->word[0] = in->word[0];
        out->word[1] = in->word[1];
        out->word[2] = in->word[2];
        out->word[3] = in->word[3];
        out->word[4] = in->word[4];
        out->word[5] = in->word[5];
        out->word[6] = in->word[6];
        out->word[7] = in->word[7];
    }
    for (; size >= 8; size -= 8, d += 8, s += 8) ((Block *)d)->word[0] = ((const Block *)s)->word[0];
    for (; size; --size) *d++ = *s++;
    return to;
}

void *memmove(void *to, const void *from, size_t size) {
    uint8_t *d = to;
    const uint8_t *s = from;
    if (d >= s + size || s >= d + size) return memcpy(to, from, size);
    if (d < s) for (; size; --size) *d++ = *s++;
    else while (size--) d[size] = s[size];
    return to;
}

void *memset(void *to, int value, size_t size) {
    uint8_t *d = to;
    const uint64_t word = (uint8_t)value * 0x0101010101010101ull;
    for (; size >= sizeof(Block); size -= sizeof(Block), d += sizeof(Block)) {
        Block *const out = (Block *)d;
        out->word[0] = word;
        out->word[1] = word;
        out->word[2] = word;
        out->word[3] = word;
        out->word[4] = word;
        out->word[5] = word;
        out->word[6] = word;
        out->word[7] = word;
    }
    for (; size >= 8; size -= 8, d += 8) ((Block *)d)->word[0] = word;
    while (size--) *d++ = (uint8_t)value;
    return to;
}

int memcmp(const void *left, const void *right, size_t size) {
    const uint8_t *a = left, *b = right;
    for (size_t i = 0; i < size; ++i)
        if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    return 0;
}
