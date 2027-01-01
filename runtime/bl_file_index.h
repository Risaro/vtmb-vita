#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "bl_bulk.h"

struct fm_name {
    const char *name;
    int32_t at;
};

static int by_name(const void *a, const void *b)
{
    return strcmp(((const struct fm_name *)a)->name, ((const struct fm_name *)b)->name);
}

#ifdef BL_GAMEOS
struct index_sort { struct fm_name *entries; size_t n; };
static void sort_part(void *opaque, unsigned index, unsigned parts)
{
    struct index_sort *s = opaque;
    size_t start = s->n * index / parts;
    qsort(s->entries + start, s->n * (index + 1) / parts - start, sizeof *s->entries, by_name);
}
#endif

static void sort_index(struct fm_name *entries, size_t n)
{
#ifdef BL_GAMEOS
    // Sort disjoint portions of our private index, never the guest tree.
    // Two helpers at most. Merge ties in original partition order.
    if (n >= 1024) {
        struct fm_name *out = malloc(n * sizeof *out);
        if (out) {
            struct index_sort s = {entries, n};
            unsigned parts = bl_parallel_parts(sort_part, &s);
            if (parts) {
                size_t pos[3], end[3];
                for (unsigned i = 0; i < parts; i++) {
                    pos[i] = n * i / parts;
                    end[i] = n * (i + 1) / parts;
                }
                for (size_t j = 0; j < n; j++) {
                    unsigned best = parts;
                    for (unsigned i = 0; i < parts; i++)
                        if (pos[i] < end[i] && (best == parts || by_name(entries + pos[i], entries + pos[best]) < 0))
                            best = i;
                    out[j] = entries[pos[best]++];
                }
                memcpy(entries, out, n * sizeof *out);
            }
            free(out);
            if (parts) return;
        }
    }
#endif
    qsort(entries, n, sizeof *entries, by_name);
}
