//
// Created by Artur Twardzik on 04/12/2026.
//

#include "libc.h"

int main(int argc, char *argv[]) {
        if (argc < 2) {
                dprintf(2, "rm: no parameter supplied.\n");
                return -1;
        }

        return unlink(argv[argc - 1]);
}
