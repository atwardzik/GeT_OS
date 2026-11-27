//
// Created by Artur Twardzik on 08/04/2026.
//

#include "config.h"

#include "errno.h"
#include "kernel/memory.h"

static runtime_config_t kconf_mutable = {
        .io_dev = {
                .uart = {
                        .enabled = true,
                        .baud_rate = 115200
                },

                .vga_display = {
                        .enabled = false
                },

                .ps2_keyboard = {
                        .enabled = true
                }
        },

        .network = {
                .enabled = false,
                .ip = {},
                .gateway = {},
                .netmask = {}
        },

        .debug = {
                .log_level = LOG_DEBUG,
                .context_switch_history = true
        },
};

runtime_config_t *const kconf = &kconf_mutable;

static void interpret_line(char *line) {
        const int eq = strcspn(line, "=");
        if (eq == strlen(line)) {
                return;
        }

        line[eq] = 0;
        const char *param = line;
        char *value = &line[eq + 1];
        value[strcspn(value, "\t\r\n")] = 0;

        if (strcmp(param, "eth") == 0) {
                if (value[0] == '1') {
                        kconf->network.enabled = true;
                }
        }
        else if (strcmp(param, "uart") == 0) {
                if (value[0] == '1') {
                        kconf->io_dev.uart.enabled = true;
                }
        }
        else if (strcmp(param, "vga") == 0) {
                if (value[0] == '1') {
                        kconf->io_dev.vga_display.enabled = true;
                }
        }
        else if (strcmp(param, "ps2") == 0) {
                if (value[0] == '1') {
                        kconf->io_dev.ps2_keyboard.enabled = true;
                }
        }
        else if (strcmp(param, "ip") == 0) {
                inet_aton(value, &kconf->network.ip);
        }
        else if (strcmp(param, "netmask") == 0) {
                inet_aton(value, &kconf->network.netmask);
        }
        else if (strcmp(param, "gateway") == 0) {
                inet_aton(value, &kconf->network.gateway);
        }
}

int load_kernel_config(struct VFS_Inode *parent) {
        if (!parent) {
                return -ENOENT;
        }

        struct Dentry config_file = {.name = "config.txt"};
        if (parent->i_op->lookup(parent, &config_file, 0) != &config_file) {
                return -1;
        }

        const int size = config_file.inode->i_size;
        if (size == 0) {
                return -1;
        }

        char *buf = kmalloc(size + 1);
        if (!buf) {
                kfree(config_file.inode);
                return -1;
        }
        buf[size] = 0;

        struct File file = {.f_inode = config_file.inode};
        config_file.inode->i_fop->read(&file, buf, size, 0);

        char *line = nullptr;
        for (line = strtok(buf, "\n"); line; line = strtok(nullptr, "\n")) {
                line[strcspn(line, "#")] = 0;
                if (!line[0]) {
                        continue;
                }

                interpret_line(line);
        }

        kfree(config_file.inode);
        kfree(buf);
        return 0;
}
