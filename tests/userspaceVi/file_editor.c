//
// Created by Artur Twardzik on 08/07/2026.
//

#include "file_editor.h"

#include "errno.h"
#include "libc.h"
#include "types.h"

static int index_file_lines(int fd, unsigned int **newlines, size_t *newlines_count) {
        if (!newlines_count) {
                return -EINVAL;
        }

        lseek(fd, 0, SEEK_SET);

        *newlines = malloc(128 * sizeof(int));
        if (!*newlines) {
                return -ENOMEM;
        }
        size_t lines_cap = 128;

        char *buf = malloc(1025);
        if (!buf) {
                return -ENOMEM;
        }

        int i = 0;
        unsigned int buf_start = 0;
        ssize_t bytes_read;
        while ((bytes_read = read(fd, buf, 1024)) > 0) { //todo: refactor nested loops
                buf[bytes_read] = 0;

                for (int j = 0; j < bytes_read; ++j) {
                        if (buf[j] == '\n' || buf[j] == 0) {
                                (*newlines)[i] = buf_start + j + 1;

                                i += 1;
                                if (i == lines_cap) {
                                        unsigned int *ptr = realloc(*newlines, lines_cap + 128);
                                        if (!ptr) {
                                                return -ENOMEM;
                                        }
                                        *newlines = ptr;
                                        lines_cap += 128;
                                }
                        }
                }
                buf_start += bytes_read;
        }
        *newlines_count = i;

        lseek(fd, 0, SEEK_SET);
        free(buf);
        return 0;
}

int read_file(const int fd, struct Line **lines, size_t *lines_count, size_t *lines_cap) {
        unsigned int *newlines = nullptr;
        size_t newlines_size = 0;
        if (index_file_lines(fd, &newlines, &newlines_size) == ENOMEM) {
                free(newlines);
                dprintf(2, "[!] The file is too long to index it's lines, so it is read-only.\n");
        }

        *lines = malloc(newlines_size * sizeof(struct Line));
        if (!*lines) {
                return -1;
        }
        memset(*lines, 0, newlines_size * sizeof(struct Line));

        int previous_newline = 0;
        for (int i = 0; i < newlines_size; ++i) {
                const int len = newlines[i] - previous_newline;
                previous_newline = newlines[i];

                char *line = malloc(len + 1);
                if (!line) {
                        return -ENOMEM; // no more memory, but already read lines stay intact
                }
                read(fd, line, len);
                line[len] = 0;

                (*lines)[i].line = line;
                (*lines)[i].line_number = i + 1;
                (*lines)[i].linecap = len;
        }

        free(newlines);
        *lines_count = newlines_size;
        *lines_cap = newlines_size * sizeof(struct Line);
        return 0;
}
