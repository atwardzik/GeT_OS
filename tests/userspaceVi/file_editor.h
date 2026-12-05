//
// Created by Artur Twardzik on 08/07/2026.
//

#ifndef OS_FILE_EDITOR_H
#define OS_FILE_EDITOR_H

#include <stddef.h>

#include "editor.h"

int read_file(int fd, struct Line **lines, size_t *lines_count, size_t *lines_cap);

#endif //OS_FILE_EDITOR_H
