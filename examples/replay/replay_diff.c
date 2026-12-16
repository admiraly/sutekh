/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "host/su_replay_compare.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

static SuReplay *open_recording(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        perror(path);
        return NULL;
    }
    SuReplay *replay = NULL;
    uint8_t *bytes = NULL;
    if (fseek(file, 0, SEEK_END) != 0) goto cleanup;
    long length = ftell(file);
    if (length <= 0 || length > 64L * 1024 * 1024 || fseek(file, 0, SEEK_SET) != 0) {
        fprintf(stderr, "%s: replay must be between 1 byte and 64 MiB\n", path);
        goto cleanup;
    }
    bytes = malloc((size_t)length);
    if (bytes == NULL || fread(bytes, 1, (size_t)length, file) != (size_t)length) {
        fprintf(stderr, "%s: could not read replay\n", path);
        goto cleanup;
    }
    SuHostError error = {0};
    if (su_replay_open(bytes, (size_t)length, &replay, &error) != SU_OK)
        fprintf(stderr, "%s: invalid replay at tick %" PRIu64 ": %s\n", path, error.tick, error.message);
cleanup:
    free(bytes);
    fclose(file);
    return replay;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s left.sureplay right.sureplay\n", argv[0]);
        return 2;
    }
    SuReplay *left = open_recording(argv[1]);
    SuReplay *right = open_recording(argv[2]);
    SuReplayComparison comparison = {0};
    uint32_t status = left && right ? su_replay_compare_checkpoints(left, right, &comparison) : SU_E_IO;
    su_replay_close(left);
    su_replay_close(right);
    if (status != SU_OK) {
        if (status == SU_E_SCHEMA_MISMATCH) fprintf(stderr, "Replay world identities differ\n");
        return 2;
    }
    if (comparison.different) {
        printf("first_different_checkpoint=%" PRIu64 "\n", comparison.first_difference);
        return 1;
    }
    if (comparison.comparable_checkpoints == 0) {
        fprintf(stderr, "No shared replay checkpoints\n");
        return 2;
    }
    printf("matching_checkpoints=%" PRIu64 "\n", comparison.comparable_checkpoints);
    return 0;
}
