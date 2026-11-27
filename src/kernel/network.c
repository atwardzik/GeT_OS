//
// Created by Artur Twardzik on 01/04/2026.
//

#include "network.h"
#include "errno.h"
#include "error.h"
#include "memory.h"
#include "proc.h"
#include "socket.h"
#include "tty.h"
#include "drivers/ethernet.h"
#include "config.h"

static constexpr size_t MAX_INTERFACES_COUNT = 1;

static constexpr size_t ETHERNET_HEADER_LENGTH = 14;

// struct Sockfs_Inode {
//         struct VFS_Inode vfs_inode;
//
//         struct Socket *socket;
// };

static struct {
        struct NetworkInterface **interfaces;

        // struct Sockfs_Inode *sockfs_root;
} network_manager __attribute__((section(".data")));

int str2mac(const char *src_mac, char *buf) {
        if (!src_mac || !buf) {
                return -EINVAL;
        }
        if (strlen(src_mac) != 17) {
                return -EINVAL;
        }

        char mac[18];
        strcpy(mac, src_mac);

        const char *byte = strtok(mac, ":");
        int i = 0;
        while (i < 6) {
                if (strlen(byte) != 2) {
                        return -EINVAL;
                }

                buf[i] = strtoul(byte, nullptr, 16);

                byte = strtok(nullptr, ":");
                i += 1;
        }

        return 0;
}

//TODO: make it ioctl
static int setup_network_information(struct NetworkInterface *interface, const char *mac_address) {
        char mac[6];
        if (str2mac(mac_address, mac) == 0) {
                memcpy(interface->mac, mac, sizeof(mac));
        }

        memcpy(interface->gateway, &kconf->network.gateway, 4);

        memcpy(interface->subnet_mask, &kconf->network.netmask, 4);

        memcpy(interface->ip, &kconf->network.ip, 4);

        return interface->setup_network_information(interface);
}

int init_network(void) {
        if (!kconf->network.enabled) {
                return -ENETDOWN;
        }

        struct NetworkInterface **interfaces = kmalloc(MAX_INTERFACES_COUNT * sizeof(*interfaces));
        if (!interfaces) {
                return -ENOMEM;
        }

        printk_status_init("Checking network adapter");
        struct NetworkInterface *eth0 = init_ethernet();
        if (IS_ERR(eth0)) {
                printk_status_finish(-ENETDOWN);
                return -ENETDOWN;
        }
        interfaces[0] = eth0;
        printk_status_finish(0);


        printk_status_init("Check link layer");
        const int lnk_off = ethernet_check_link_on(eth0) ? 0 : 1;
        printk_status_finish(lnk_off);
        if (lnk_off) {
                return -ENETDOWN;
        }

        printk_status_init("Setting up network adapter");
        // TODO: dhcp protocol
        const char *mac_addr = "de:ad:01:10:be:ef";
        const int res = setup_network_information(eth0, mac_addr);


        network_manager.interfaces = interfaces;
        printk_status_finish(res);
        const auto c = (unsigned char *) &kconf->network.ip.s_addr;
        char buf[80] = {};
        snprintf(buf, 80, "Network adapter set up to: %i.%i.%i.%i de:ad:01:10:be:ef",
                 (int) c[0], (int) c[1], (int) c[2], (int) c[3]);
        printk_status_info(buf);

        return 0;
}

int sys_socket(int domain, int type, int protocol) {
        if (domain != AF_INET) {
                return -EAFNOSUPPORT;
        }

        struct Process *current_process = scheduler_get_current_process();
        if (current_process->files.count >= MAX_OPEN_FILE_DESCRIPTORS) {
                return -EMFILE;
        }

        if (!ethernet_check_link_on(network_manager.interfaces[0])) {
                return -ENETDOWN;
        }

        // TODO: make it dependent on network interfaces connected
        struct Socket *socket = nullptr;
        int res;
        switch (type) {
                case SOCK_STREAM:
                        socket = network_manager.interfaces[0]->create_socket();
                        if (IS_ERR(socket)) {
                                return -ENOSOCKFREE;
                        }
                        res = socket->s_op->open(socket, TCP);
                        break;
                case SOCK_DGRAM:
                        socket = network_manager.interfaces[0]->create_socket();
                        if (IS_ERR(socket)) {
                                return -ENOSOCKFREE;
                        }
                        res = socket->s_op->open(socket, UDP);
                        break;
                case SOCK_RAW:
                        socket = network_manager.interfaces[0]->create_raw_socket();
                        if (IS_ERR(socket)) {
                                return -ENOSOCKFREE;
                        }
                        res = socket->s_op->open(socket, MACRAW);
                        break;
                default:
                        return -EPROTONOSUPPORT;
        }

        if (res < 0) {
                return res;
        }

        for (size_t i = 0; i < MAX_OPEN_FILE_DESCRIPTORS; ++i) {
                if (current_process->files.fdtable[i] == nullptr) {
                        current_process->files.fdtable[i] = &socket->file;
                        current_process->files.count += 1;

                        return i;
                }
        }

        return -ENOSOCKFREE;
}

int sys_bind(int sockfd, const struct sockaddr *addr, size_t addrlen) {
        const struct Process *current_process = scheduler_get_current_process();
        if (sockfd >= MAX_OPEN_FILE_DESCRIPTORS || sockfd < 0 || current_process->files.fdtable[sockfd] == nullptr) {
                return -EBADF;
        }

        struct File *socket_file = current_process->files.fdtable[sockfd];
        struct Socket *socket = (struct Socket *) socket_file;

        // const uint16_t port = (addr->sa_data[1] << 8) | (addr->sa_data[0]); // FIXME: endianess dependent
        return socket->s_op->bind(socket, *(uint16_t *) &addr->sa_data);
}

int sys_listen(int sockfd, [[maybe_unused]] int backlog) {
        const struct Process *current_process = scheduler_get_current_process();
        if (sockfd >= MAX_OPEN_FILE_DESCRIPTORS || sockfd < 0 || current_process->files.fdtable[sockfd] == nullptr) {
                return -EBADF;
        }

        struct File *socket_file = current_process->files.fdtable[sockfd];
        struct Socket *socket = (struct Socket *) socket_file;

        return socket->s_op->listen(socket);
}

int sys_accept(int sockfd, struct sockaddr *addr, size_t addrlen) {
        const struct Process *current_process = scheduler_get_current_process();
        if (sockfd >= MAX_OPEN_FILE_DESCRIPTORS || sockfd < 0 || current_process->files.fdtable[sockfd] == nullptr) {
                return -EBADF;
        }

        struct File *socket_file = current_process->files.fdtable[sockfd];
        struct Socket *socket = (struct Socket *) socket_file;

        int res = socket->s_op->accept(socket, addr, addrlen);
        return res < 0 ? res : sockfd; // for POSIX compliancy, return socket number (even though it is the same socket)
}

int sys_connect(int sockfd, const struct sockaddr *addr, size_t addrlen) {
        const struct Process *current_process = scheduler_get_current_process();
        if (sockfd >= MAX_OPEN_FILE_DESCRIPTORS || sockfd < 0 || current_process->files.fdtable[sockfd] == nullptr) {
                sys_write(1, "[!] There is no such socket descriptor\n", 39);
                __asm__("bkpt   #0");
                return -EBADF;
        }

        struct File *socket_file = current_process->files.fdtable[sockfd];
        struct Socket *socket = (struct Socket *) socket_file;

        return socket->s_op->connect(socket, addr, addrlen);
}
