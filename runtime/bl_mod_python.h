#pragma once
#include <string.h>
#include <strings.h>

// The embedded interpreter searches loader/python before Vampire/python.
// Expose the selected patch there when running without the PC loader.
static inline const char *bl_patch_name(const char *args)
{
    while (args && *args) {
        args += strspn(args, " \t");
        size_t n = strcspn(args, " \t");
        if (n == 5 && !strncasecmp(args, "-game", n)) {
            args += n;
            args += strspn(args, " \t");
            int quoted = *args == '"';
            args += quoted;
            n = strcspn(args, quoted ? "\"" : " \t");
            if (quoted && args[n] != '"') return NULL;
            static const char *const names[] = {"Unofficial_Patch", "Unofficial_Patch_RU"};
            for (unsigned i = 0; i < 2; i++)
                if (strlen(names[i]) == n && !strncasecmp(args, names[i], n)) return names[i];
            return NULL;
        }
        args += n;
    }
    return NULL;
}

static inline const char *bl_loader_suffix(const char *rest)
{
    static const char prefix[] = "\\loader\\python";
    size_t n = sizeof prefix - 1;
    if (strncasecmp(rest, prefix, n) || (rest[n] && rest[n] != '\\')) return NULL;
    return rest + sizeof "\\loader" - 1;
}
