#include "core/internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (!data || size < 4 || size > (4u << 20)) return 0;
    char tmpl[] = "/tmp/ll-fuzz-bundle-XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return 0;
    if (write(fd, data, size) != (ssize_t)size) {
        close(fd);
        unlink(tmpl);
        return 0;
    }
    close(fd);
    ll_bundle *b = NULL;
    char err[256] = {0};
    if (ll_bundle_open(tmpl, &b, err, sizeof(err)) == 0) {
        size_t n = ll_bundle_entry_count(b);
        for (size_t i = 0; i < n; i++) {
            const char *name = ll_bundle_entry_name(b, i);
            char *out = NULL;
            size_t len = 0;
            if (name && ll_bundle_read(b, name, &out, &len, err, sizeof(err)) == 0) free(out);
        }
        ll_bundle_free(b);
    }
    unlink(tmpl);
    return 0;
}
