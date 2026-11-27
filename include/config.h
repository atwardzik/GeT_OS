//
// Created by Artur Twardzik on 08/04/2026.
//

#ifndef OS_CONFIG_H
#define OS_CONFIG_H

#include "fs/file.h"

#include <stdint.h>

typedef struct {
        struct {
                struct {
                        bool enabled;
                        uint32_t baud_rate;
                } uart;

                struct {
                        bool enabled;
                } vga_display;

                struct {
                        bool enabled;
                } ps2_keyboard;
        } io_dev;

        struct {
                bool enabled;

                struct in_addr ip;
                struct in_addr gateway;
                struct in_addr netmask;
        } network;

        struct {
                enum {
                        LOG_NONE, LOG_DEBUG
                } log_level;

                bool context_switch_history;
        } debug;
} runtime_config_t;

extern runtime_config_t *const kconf;

int load_kernel_config(struct VFS_Inode *inode);

#endif //OS_CONFIG_H
