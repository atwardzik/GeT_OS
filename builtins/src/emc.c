#include "libc.h"

int main(int argc, char *argv[]) {
        const int fd = open("lfile.txt", O_RDONLY, 0);
        if (fd < 0) {
                dprintf(2, "No such file.\n");

                return -1;
        }

        const unsigned long file_len = lseek(fd, 0, SEEK_END);
        char *buffer = malloc(file_len);

        while (true) {
                lseek(fd, 0, SEEK_SET);
                read(fd, buffer, file_len);

                unsigned long bytes_read = 0;
                int i = 1;
                do {
                        const char *buf = &buffer[bytes_read];
                        bytes_read += 1;

                        if (bytes_read) {
                                write(1, buf, 1);
                        }
                } while (bytes_read < file_len);
        }

        free(buffer);

        close(fd);
        return 0;
}
