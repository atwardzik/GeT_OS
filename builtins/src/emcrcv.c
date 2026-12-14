//
// Created by Artur Twardzik on 13/12/2026.
//

#include "libc.h"
#include "socket.h"

int main(void) {
        const int fd = open("log.txt", O_CREAT | O_WRONLY | O_TRUNC, 0);
        if (fd < 0) {
                dprintf(2, "Could not create a file.\n");
                return -1;
        }


        int sockfd = socket(AF_INET, SOCK_DGRAM, 0);

        struct sockaddr_in source = {AF_INET, htons(2513)};
        bind(sockfd, (struct sockaddr *) &source, sizeof(source));

        struct sockaddr_in servaddr = {};
        inet_aton("192.168.2.200", &servaddr.sin_addr);
        servaddr.sin_port = htons(5000);
        servaddr.sin_family = AF_INET;
        if (connect(sockfd, (struct sockaddr *) &servaddr, sizeof(servaddr)) < 0) {
                dprintf(2, "Error Connect Failed\n");
        }


        constexpr size_t bufsz = 513;
        char buf[bufsz] = {"RDY"};
        write(sockfd, buf, 32);
        time_t tm = time(nullptr);
        snprintf(buf, bufsz, "Program start time: %s\n", ctime(&tm));

        const char *rcv_fmt = "[%s]: %s\n";
        size_t offset = strlen(buf);
        while (1) {
                char tmp[41];
                ssize_t rcv_len = read(sockfd, tmp, 40); //first 8 bytes are addresses
                if (rcv_len <= 0) {
                        continue;
                }
                if (rcv_len < 40) {
                        tmp[rcv_len] = 0;
                }
                else {
                        tmp[40] = 0;
                }
                const char *pkt = tmp + 8;

                tm = time(nullptr);
                int to_write = snprintf(buf + offset, bufsz - offset, rcv_fmt, ctime(&tm), pkt);
                if (offset + to_write >= bufsz) {
                        write(fd, buf, 512);

                        size_t tail_len = to_write - (bufsz - 1 - offset);
                        snprintf(buf, bufsz, rcv_fmt, ctime(&tm), pkt);
                        memmove(buf, buf + bufsz - offset - 1, tail_len);
                        offset = tail_len;
                }
                else {
                        offset += to_write;
                }
        }

        close(sockfd);

        return 0;
}
