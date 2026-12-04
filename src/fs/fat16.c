//
// Created by Artur Twardzik on 03/06/2026.
//

#include "fat16.h"

#include "errno.h"
#include "libc.h"
#include "kernel/error.h"
#include "kernel/memory.h"
#include "kernel/proc.h"

//FIXME: THIS IS ALL HIGHLY UNTESTED FOR BLOCK SIZES OTHER THAN 512

// Sub-directories are created by allocating a cluster which then are cleared
// so it doesn't contain any directory entries. Two default entries are then
// created: The '.' entry point to the directory itself, and the '..' entry
// points to the parent directory. If the contents of a sub-directory grows
// beyond what can be in the cluster a new cluster is allocated in the same way
// as for files.

struct FAT16_BootRecord {
        uint8_t jump_code[3];
        const char oem_name[8];
        uint16_t bytes_per_sector;
        uint8_t sectors_per_cluster;
        uint16_t reserved_sectors;
        uint8_t FAT_copies;
        uint16_t max_root_dentries;
        uint16_t small_part_sectors_count;
        uint8_t media_descriptor;
        uint16_t sectors_per_FAT;
        uint16_t sectors_per_track;
        uint16_t heads_count;
        uint32_t hidden_sectors;
        uint32_t large_part_sectors_count;
        uint16_t drive_number;
        uint8_t extended_boot_signature;
        uint32_t volume_serial_number;
        const char volume_label[11];
        const char fs_type[8];
        uint8_t bootstrap_code[448];
        uint8_t boot_sector_signature;
} __attribute__((packed));

struct FAT16_SuperBlockOperations {
        struct SuperBlockOperations s_op;

        struct HardDriveOperations hd_op;
};

static constexpr size_t FAT_SECTOR_CACHE_SIZE = 256;

struct FAT16_SuperBlock {
        struct SuperBlock sb;

        struct FAT16_BootRecord boot_record;

        uint16_t fat_first_sector;
        uint16_t data_region_start;

        uint16_t FAT_cached_sector;
        uint16_t FAT_sector_cache[FAT_SECTOR_CACHE_SIZE];
};

struct FAT16_Inode {
        struct VFS_Inode vfs_inode;

        union {
                uint16_t first_cluster;
                uint16_t absolute_first_sector;
        };

        uint16_t parent_dentry_index;
};

struct FAT16_DirectoryEntries {
        struct FAT16_DirectoryEntry *dentries;
        unsigned int count;
};


static struct InodeOperations *i_op;
static struct FileOperations *i_fop;


static struct VFS_Inode *FAT16_alloc_inode(struct SuperBlock *sb) {
        struct FAT16_Inode *inode = kmalloc(sizeof(*inode));
        if (!inode) {
                return nullptr;
        }

        memset(inode, 0, sizeof(*inode));
        inode->vfs_inode.i_op = i_op;
        inode->vfs_inode.i_fop = i_fop;
        inode->vfs_inode.i_sb = sb;

        return (struct VFS_Inode *) inode;
}

static void FAT16_destroy_inode(struct VFS_Inode *) {}

static struct FAT16_DirectoryEntries FAT16_get_existing_rootdir_dentries(const struct FAT16_Inode *inode) {
        const auto sb = (struct FAT16_SuperBlock *) inode->vfs_inode.i_sb;
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;

        const int bytes_per_cluster = sb->boot_record.bytes_per_sector * sb->boot_record.sectors_per_cluster;

        int offset = 0;
        int dentries_size = bytes_per_cluster;
        struct FAT16_DirectoryEntries dentries = {.dentries = kmalloc(dentries_size), .count = 0};
        if (!dentries.dentries) {
                return (struct FAT16_DirectoryEntries){.dentries = nullptr, .count = 0};
        }

        do {
                if (sb_op->hd_op.read_block(inode->absolute_first_sector + offset / sb->boot_record.bytes_per_sector,
                                            bytes_per_cluster,
                                            (void *) dentries.dentries + offset) != 0
                ) {
                        return dentries;
                }

                for (int i = dentries.count;
                     i < (offset + bytes_per_cluster) / sizeof(struct FAT16_DirectoryEntry);
                     ++i
                ) {
                        if (dentries.dentries[i].filename[0] == 0x00) {
                                return dentries;
                        }
                        dentries.count += 1;
                }

                offset += bytes_per_cluster;
                dentries_size += bytes_per_cluster;
                const auto new_dentries = krealloc(dentries.dentries, dentries_size);
                if (!new_dentries) {
                        return dentries;
                }
                dentries.dentries = new_dentries;
        } while (offset < inode->vfs_inode.i_size);

        return dentries;
}

static struct FAT16_DirectoryEntries FAT16_get_all_rootdir_dentries(const struct FAT16_Inode *inode) {
        //fixme: it is not strictly necessary to get all entries every time, as it takes around 16KiB, instead add sufficient entries for new file creation (ensure existence of empty dentry)
        const auto sb = (struct FAT16_SuperBlock *) inode->vfs_inode.i_sb;
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;

        struct FAT16_DirectoryEntries dentries = {.dentries = kmalloc(inode->vfs_inode.i_size), .count = 0};
        if (!dentries.dentries) {
                return (struct FAT16_DirectoryEntries){.dentries = nullptr, .count = 0};
        }

        if (sb_op->hd_op.read_block(inode->absolute_first_sector,
                                    inode->vfs_inode.i_size,
                                    (void *) dentries.dentries) != 0
        ) {
                return dentries;
        }

        dentries.count = inode->vfs_inode.i_size / sizeof(struct FAT16_DirectoryEntry);
        return dentries;
}

static ssize_t FAT16_read(struct File *file, void *buf, const size_t count, const off_t file_offset);

static struct FAT16_DirectoryEntries FAT16_get_all_dentries(const struct FAT16_Inode *inode) {
        struct FAT16_DirectoryEntries dentries = {0};
        if (inode->absolute_first_sector ==
            ((struct FAT16_Inode *) inode->vfs_inode.i_sb->s_root->inode)->absolute_first_sector) {
                dentries = FAT16_get_all_rootdir_dentries(inode);
        }
        else {
                void *entries = kmalloc(inode->vfs_inode.i_size);
                if (!entries) {
                        return (struct FAT16_DirectoryEntries){.dentries = nullptr, .count = 0};
                }

                struct File parent_wrapper = {.f_inode = (struct VFS_Inode *) inode};
                if (FAT16_read(&parent_wrapper, entries, inode->vfs_inode.i_size, 0) != inode->vfs_inode.i_size) {
                        return (struct FAT16_DirectoryEntries){.dentries = nullptr, .count = 0};
                        //why would that happen?
                }

                dentries.dentries = entries;
                dentries.count = inode->vfs_inode.i_size / sizeof(struct FAT16_DirectoryEntry);
        }

        return dentries;
}

static uint16_t FAT16_find_next_cluster(struct FAT16_SuperBlock *sb, const uint16_t current_cluster) {
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;
        const uint16_t current_cluster_FAT_sector = current_cluster / FAT_SECTOR_CACHE_SIZE;
        const uint16_t current_cluster_position_in_FAT_sector = current_cluster % FAT_SECTOR_CACHE_SIZE;

        const uint16_t FAT_cached_range_start = sb->FAT_cached_sector * FAT_SECTOR_CACHE_SIZE;
        const uint16_t FAT_cached_range_end = (sb->FAT_cached_sector + 1) * FAT_SECTOR_CACHE_SIZE;

        if (FAT_cached_range_start <= current_cluster && current_cluster < FAT_cached_range_end) {
                return sb->FAT_sector_cache[current_cluster_position_in_FAT_sector];
        }


        sb_op->hd_op.read_block(sb->fat_first_sector + current_cluster_FAT_sector,
                                sizeof(uint16_t) * FAT_SECTOR_CACHE_SIZE,
                                (char *) sb->FAT_sector_cache
        );
        sb->FAT_cached_sector = current_cluster_FAT_sector;
        return sb->FAT_sector_cache[current_cluster_position_in_FAT_sector];
}

static uint16_t FAT16_find_next_free_cluster(struct FAT16_SuperBlock *sb) {
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;
        const auto cluster_count = sb->boot_record.small_part_sectors_count / sb->boot_record.sectors_per_cluster;

        for (int i = 0; i < cluster_count / FAT_SECTOR_CACHE_SIZE; ++i) {
                sb_op->hd_op.read_block(sb->fat_first_sector + i,
                                        sizeof(uint16_t) * FAT_SECTOR_CACHE_SIZE,
                                        (char *) sb->FAT_sector_cache
                );
                sb->FAT_cached_sector = i;

                int j = i == 0 ? 2 : 0;
                for (; j < FAT_SECTOR_CACHE_SIZE; ++j) {
                        if (sb->FAT_sector_cache[j] == 0x0000) {
                                return i * FAT_SECTOR_CACHE_SIZE + j;
                        }
                }
        }

        return 0;
}

static ssize_t FAT16_read_cluster_chain(
        const struct File *file, void *buf, const size_t count, const off_t file_offset
) {
        const struct FAT16_Inode *inode = (struct FAT16_Inode *) file->f_inode;
        if (file_offset >= inode->vfs_inode.i_size) {
                ((char *) buf)[0] = 0;
                return 0;
        }
        const auto sb = (struct FAT16_SuperBlock *) file->f_inode->i_sb;
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;

        const uint16_t bytes_per_sector = sb->boot_record.bytes_per_sector;
        const uint16_t bytes_per_cluster = sb->boot_record.sectors_per_cluster * bytes_per_sector;

        const off_t cluster_start_offset = file_offset / bytes_per_cluster;
        const off_t offset_in_cluster = file_offset - (cluster_start_offset * bytes_per_cluster);


        uint16_t cluster = inode->first_cluster;
        //determine cluster for current file offset
        for (int i = 0; i < cluster_start_offset; ++i) {
                cluster = FAT16_find_next_cluster(sb, cluster);
        }

        int i = 0;
        char *temp_buf = kmalloc(bytes_per_cluster);
        if (!temp_buf) {
                return -ENOMEM;
        }

        size_t remaining_bytes = count;
        do {
                const uint16_t physical_sector = sb->data_region_start +
                                                 ((cluster - 2) * sb->boot_record.sectors_per_cluster);


                if (sb_op->hd_op.read_block(physical_sector, bytes_per_cluster, temp_buf) != 0) {
                        return -1; //could not read sectors
                }

                const size_t skip = (i == 0 && offset_in_cluster > 0) ? offset_in_cluster : 0;
                const size_t valid_data_len = bytes_per_cluster - skip;
                const size_t to_copy = remaining_bytes > valid_data_len ? valid_data_len : remaining_bytes;

                memcpy(buf + count - remaining_bytes, temp_buf + skip, to_copy);
                remaining_bytes -= to_copy;
                i += 1;

                cluster = FAT16_find_next_cluster(sb, cluster);
                //fixme: what if file_offset + count > filesize?
        } while (remaining_bytes && cluster >= 3 && cluster < 0xfff0);

        kfree(temp_buf);
        return count - remaining_bytes;
}

static ssize_t FAT16_write_cluster_chain(struct File *file, void *buf, const size_t count, const off_t file_offset) {
        const auto inode = (struct FAT16_Inode *) file->f_inode;
        const auto sb = (struct FAT16_SuperBlock *) inode->vfs_inode.i_sb;
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;

        const auto bytes_per_sector = sb->boot_record.sectors_per_cluster * sb->boot_record.bytes_per_sector;
        uint16_t current_cluster = inode->first_cluster;
        off_t cluster_offset = file_offset;
        while (cluster_offset > bytes_per_sector) {
                current_cluster = FAT16_find_next_cluster(sb, current_cluster);
                cluster_offset -= bytes_per_sector;
        }

        int total_written_bytes = 0;
        char *cluster_buf = kmalloc(bytes_per_sector);
        if (!cluster_buf) {
                return -ENOMEM;
        }
        uint32_t physical_sector = sb->data_region_start +
                                   (current_cluster - 2) * sb->boot_record.sectors_per_cluster;
        if (cluster_offset || cluster_offset + count < bytes_per_sector) {
                sb_op->hd_op.read_block(physical_sector, bytes_per_sector, cluster_buf);
        }

        const size_t available = bytes_per_sector - cluster_offset;
        size_t to_write = count > available ? available : count;
        memcpy(cluster_buf + cluster_offset, buf, to_write);

        sb_op->hd_op.write_block(physical_sector, bytes_per_sector, cluster_buf);
        total_written_bytes += to_write;

        while (total_written_bytes < count) {
                current_cluster = FAT16_find_next_cluster(sb, current_cluster);
                physical_sector = sb->data_region_start +
                                  (current_cluster - 2) * sb->boot_record.sectors_per_cluster;


                to_write = count - total_written_bytes < bytes_per_sector
                                   ? count - total_written_bytes
                                   : bytes_per_sector;
                if (to_write < bytes_per_sector) {
                        sb_op->hd_op.read_block(physical_sector, bytes_per_sector, cluster_buf);
                }
                memcpy(cluster_buf, buf + total_written_bytes, to_write);

                sb_op->hd_op.write_block(physical_sector, bytes_per_sector, cluster_buf);

                total_written_bytes += to_write;
        }

        kfree(cluster_buf);

        return total_written_bytes;
}


static ssize_t FAT16_read(struct File *file, void *buf, const size_t count, const off_t file_offset) {
        const struct FAT16_Inode *inode = (struct FAT16_Inode *) file->f_inode;
        const auto sb = (struct FAT16_SuperBlock *) file->f_inode->i_sb;

        const uint16_t root_cluster = ((struct FAT16_Inode *) sb->sb.s_root->inode)->first_cluster;

        if (inode->first_cluster == root_cluster) {
                const struct FAT16_DirectoryEntries dentries = FAT16_get_existing_rootdir_dentries(inode);

                const size_t to_copy = file_offset + count > dentries.count * sizeof(struct FAT16_DirectoryEntry)
                                               ? 0
                                               : count;

                memcpy(buf, ((void *) dentries.dentries) + file_offset, to_copy);

                kfree(dentries.dentries);
                return to_copy;
        }

        const size_t bytes_to_read = file_offset + count > inode->vfs_inode.i_size
                                             ? inode->vfs_inode.i_size - file_offset
                                             : count;

        return FAT16_read_cluster_chain(file, buf, bytes_to_read, file_offset);
}

static struct Dentry *FAT16_lookup(struct VFS_Inode *parent, struct Dentry *file, unsigned int) {
        const struct FAT16_Inode *inode = (struct FAT16_Inode *) parent;

        if (strcmp(file->name, ".") == 0) {
                file->inode = parent;
                return file;
        }

        const struct FAT16_DirectoryEntries dentries = FAT16_get_all_dentries(inode);
        if (dentries.count == 0) {
                kfree(dentries.dentries);
                return ERR_PTR(-ENOMEM);
        }

        const struct FAT16_DirectoryEntry *dentry = &dentries.dentries[0];
        int i = 0;
        while (dentry->filename[0] != 0x00) {
                char buf[16];
                FAT16_decode_entry_name(dentry, buf);
                if (strcasecmp(buf, file->name) == 0) {
                        const auto found = (struct FAT16_Inode *) FAT16_alloc_inode(inode->vfs_inode.i_sb);
                        found->first_cluster = dentry->first_cluster;
                        found->vfs_inode.i_size = dentry->file_size;
                        found->vfs_inode.parent = (struct VFS_Inode *) parent;
                        found->parent_dentry_index = i;
                        //todo: creation, access and modification time

                        file->inode = (struct VFS_Inode *) found;
                        kfree(dentries.dentries);
                        return file;
                }

                i += 1;
                dentry = &dentries.dentries[i];
        }

        kfree(dentries.dentries);
        return nullptr;
}

static int FAT16_close(struct File *file) {
        if (file->f_inode != file->f_inode->i_sb->s_root->inode) {
                kfree(file->f_inode);
        }

        memset(file, 0, sizeof(*file));
        kfree(file);
        file = nullptr;
}

static ssize_t FAT16_readdir(struct VFS_Inode *inode, struct File *file, void *buf, const size_t count) {
        const struct FAT16_DirectoryEntries dentries = FAT16_get_all_dentries((struct FAT16_Inode *) inode);

        struct DirectoryEntry *vfs_dentries = buf;
        const size_t vfs_dentries_size = count / sizeof(struct DirectoryEntry);
        size_t total_written_bytes = 0;

        int entry_index = 0;
        for (int i = 0; i < vfs_dentries_size; ++i) {
                if (i >= dentries.count) {
                        break;
                }

                memset(&vfs_dentries[i], 0, sizeof(struct DirectoryEntry));

                const struct FAT16_DirectoryEntry *entry = &dentries.dentries[entry_index];

                while (entry->filename[0] == 0xe5 ||                //deleted
                       entry->attributes & 0x0f ||                  //LFN
                       entry->attributes & FAT16_ATTRIB_HIDDEN ||   //hidden file
                       entry->attributes & FAT16_ATTRIB_VOLUME_NAME //disk name
                ) {
                        entry_index += 1;
                        entry = &dentries.dentries[entry_index];
                }

                if (entry->filename[0] == 0) {
                        break;
                }
                FAT16_decode_entry_name(entry, vfs_dentries[i].name);

                entry_index += 1;
                total_written_bytes += sizeof(struct DirectoryEntry);
        }

        kfree(dentries.dentries);
        return total_written_bytes;
}

static int FAT16_mark_cluster(struct FAT16_SuperBlock *sb, const uint16_t cluster, const uint16_t value) {
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;
        const uint16_t current_cluster_FAT_sector = cluster / FAT_SECTOR_CACHE_SIZE;
        const uint16_t current_cluster_position_in_FAT_sector = cluster % FAT_SECTOR_CACHE_SIZE;

        const uint16_t FAT_cached_range_start = sb->FAT_cached_sector * FAT_SECTOR_CACHE_SIZE;
        const uint16_t FAT_cached_range_end = (sb->FAT_cached_sector + 1) * FAT_SECTOR_CACHE_SIZE;

        if (!(FAT_cached_range_start <= cluster && cluster < FAT_cached_range_end)) {
                sb_op->hd_op.read_block(sb->fat_first_sector + current_cluster_FAT_sector,
                                        sizeof(uint16_t) * FAT_SECTOR_CACHE_SIZE,
                                        (char *) sb->FAT_sector_cache
                );
                sb->FAT_cached_sector = current_cluster_FAT_sector;
        }

        sb->FAT_sector_cache[current_cluster_position_in_FAT_sector] = value;
        sb_op->hd_op.write_block(
                sb->fat_first_sector + current_cluster_FAT_sector,
                sizeof(uint16_t) * FAT_SECTOR_CACHE_SIZE,
                (char *) sb->FAT_sector_cache
        );

        return 0;
}

static int write_consecutive_sectors(
        const struct FAT16_Inode *inode, uint32_t physical_sector, void *buf, const size_t count, off_t offset
) {
        const auto sb = (struct FAT16_SuperBlock *) inode->vfs_inode.i_sb;
        const auto sb_op = (struct FAT16_SuperBlockOperations *) sb->sb.s_op;
        const auto bytes_per_sector = sb->boot_record.bytes_per_sector;

        int total_written_bytes = 0;

        while (offset >= bytes_per_sector) {
                physical_sector += 1;
                offset -= bytes_per_sector;
        }


        char *sector_buf = kmalloc(bytes_per_sector);
        if (!sector_buf) {
                return -ENOMEM;
        }
        if (offset || offset + count < bytes_per_sector) {
                sb_op->hd_op.read_block(physical_sector, bytes_per_sector, sector_buf);
        }

        size_t to_write = offset + count > bytes_per_sector ? bytes_per_sector - offset : count;
        memcpy(sector_buf + offset, buf, to_write);

        sb_op->hd_op.write_block(physical_sector, bytes_per_sector, buf);
        total_written_bytes = to_write;


        while (total_written_bytes < count) {
                physical_sector += 1;

                to_write = count - total_written_bytes < bytes_per_sector
                                   ? count - total_written_bytes
                                   : bytes_per_sector;
                if (to_write < bytes_per_sector) {
                        sb_op->hd_op.read_block(physical_sector, bytes_per_sector, sector_buf);
                }
                memcpy(sector_buf, buf + total_written_bytes, to_write);

                sb_op->hd_op.write_block(physical_sector, bytes_per_sector, sector_buf);

                total_written_bytes += bytes_per_sector;
        }

        kfree(sector_buf);
        return total_written_bytes > count ? count : total_written_bytes;
}

enum ClusterResult {
        CLUSTER_OK,

        INVALID_CLUSTER,
        NO_AVAILABLE_CLUSTERS,
};

static enum ClusterResult adjust_allocated_clusters(struct FAT16_Inode *inode, const size_t expected_size) {
        const auto sb = (struct FAT16_SuperBlock *) inode->vfs_inode.i_sb;
        const auto bytes_per_sector = sb->boot_record.sectors_per_cluster * sb->boot_record.bytes_per_sector;

        if (inode->first_cluster == 0x0000) {
                const uint16_t cluster = FAT16_find_next_free_cluster(sb);
                if (!cluster) {
                        return NO_AVAILABLE_CLUSTERS;
                }
                FAT16_mark_cluster(sb, cluster, 0xffff);
                inode->first_cluster = cluster;
        }

        if (inode->first_cluster < 3 || inode->first_cluster >= 0xfff0) {
                return INVALID_CLUSTER;
        }


        uint16_t cluster = inode->first_cluster;
        uint16_t next_cluster = FAT16_find_next_cluster(sb, cluster);
        int chain_depth = 1;
        while (next_cluster < 0xfff0) {
                cluster = next_cluster;
                next_cluster = FAT16_find_next_cluster(sb, cluster);
                chain_depth += 1;
        }
        while (expected_size >= chain_depth * bytes_per_sector) {
                const uint16_t new_cluster = FAT16_find_next_free_cluster(sb);
                if (!new_cluster) {
                        return NO_AVAILABLE_CLUSTERS;
                }

                FAT16_mark_cluster(sb, cluster, new_cluster);
                FAT16_mark_cluster(sb, new_cluster, 0xffff);

                cluster = new_cluster;
                chain_depth += 1;
        }

        //todo: what about the opposite situation? I.e. shrinking the file
        return CLUSTER_OK;
}

static ssize_t FAT16_write(struct File *file, void *buf, const size_t count, const off_t file_offset) {
        const auto inode = (struct FAT16_Inode *) file->f_inode;
        const auto parent = (struct FAT16_Inode *) inode->vfs_inode.parent;
        const auto rootdir = (struct FAT16_Inode *) inode->vfs_inode.i_sb->s_root->inode;

        int rc = 0;
        ssize_t total_written_bytes = 0;

        if (inode->absolute_first_sector == rootdir->absolute_first_sector) {
                return write_consecutive_sectors(inode, inode->absolute_first_sector, buf, count, file_offset);
        }

        //fixme: temporary condition for writing only into root directory
        if (parent != rootdir) {
                return -EINVAL;
        }

        const struct FAT16_DirectoryEntries dentries = FAT16_get_all_dentries(parent);
        if (inode->parent_dentry_index >= dentries.count) {
                kfree(dentries.dentries);
                return -ENOENT;
        }
        struct FAT16_DirectoryEntry *dentry = &dentries.dentries[inode->parent_dentry_index];
        inode->first_cluster = dentry->first_cluster;

        switch (adjust_allocated_clusters(inode, file_offset + count)) {
                case INVALID_CLUSTER:
                        rc = -ENOENT;
                        goto update;
                case NO_AVAILABLE_CLUSTERS:
                        rc = -EDQUOT;
                        goto update;
                default:
                        break;
        }
        dentry->first_cluster = inode->first_cluster;

        total_written_bytes = FAT16_write_cluster_chain(file, buf, count, file_offset);
        if (total_written_bytes < 0) {
                return 1; //why would that happen?
        }
        rc = total_written_bytes;

update:
        //update parent (root) directory entries
        const auto end_offset = file_offset + total_written_bytes;
        inode->vfs_inode.i_size = end_offset > inode->vfs_inode.i_size
                                          ? file_offset + total_written_bytes
                                          : inode->vfs_inode.i_size;
        dentry->file_size = end_offset > dentry->file_size
                                    ? file_offset + total_written_bytes
                                    : dentry->file_size;
        write_consecutive_sectors(parent,
                                  parent->absolute_first_sector, //fixme: only valid for rootdir!
                                  dentries.dentries,
                                  dentries.count * sizeof(struct FAT16_DirectoryEntry),
                                  0
        );
        kfree(dentries.dentries);

        return rc;
}

static int find_free_dentry(const struct FAT16_DirectoryEntries *dentries) {
        for (int i = 0; i < dentries->count; ++i) {
                if (dentries->dentries[i].filename[0] == 0x00 || dentries->dentries[i].filename[0] == 0xe5) {
                        return i;
                }
        }

        return -1;
}

static int FAT16_create_file(struct FAT16_Inode *parent, const struct Dentry *new_file, uint16_t mode) {
        //todo: subdirectories support
        const auto inode = (struct FAT16_Inode *) new_file->inode;
        if (!inode) {
                return -EINVAL;
        }

        struct Dentry file = {.name = new_file->name};
        if (FAT16_lookup((struct VFS_Inode *) parent, &file, 0)) {
                return -EEXIST;
        }

        const struct FAT16_DirectoryEntries dentries = FAT16_get_all_dentries(parent);

        const int free_direntry = find_free_dentry(&dentries);
        if (free_direntry < 0) {
                //todo: after supporting subdirectories just add next dentry
                kfree(dentries.dentries);
                return -EDQUOT;
        }


        struct FAT16_DirectoryEntry *dirent = &dentries.dentries[free_direntry];
        memset(dirent, 0, sizeof(struct FAT16_DirectoryEntry));
        FAT16_encode_entry_name(new_file->name, dirent);
        struct File parent_wrapper = {.f_inode = (struct VFS_Inode *) parent};
        FAT16_write(&parent_wrapper, dentries.dentries, dentries.count * sizeof(struct FAT16_DirectoryEntry), 0);

        inode->vfs_inode.parent = (struct VFS_Inode *) parent;
        inode->parent_dentry_index = free_direntry;

        kfree(dentries.dentries);
        return 0;
}

static int invalidate_cluster_chain(struct FAT16_SuperBlock *sb, const uint16_t first_cluster) {
        if (first_cluster == 0x0000) {
                return 0;
        }

        uint16_t cluster = first_cluster;
        uint16_t next_cluster;
        do {
                next_cluster = FAT16_find_next_cluster(sb, cluster);
                FAT16_mark_cluster(sb, cluster, 0);

                cluster = next_cluster;
        } while (next_cluster < 0xfff0);

        return 0;
}

static int FAT16_delete_file(struct FAT16_Inode *parent, struct Dentry *file) {
        const auto inode = (struct FAT16_Inode *) file->inode;
        const auto rootdir = (struct FAT16_Inode *) inode->vfs_inode.i_sb->s_root->inode;

        int rc = -ENOENT;

        if (inode->absolute_first_sector == rootdir->absolute_first_sector) {
                return -EINVAL;
        }

        //fixme: temporary condition for writing only into root directory
        if (parent != rootdir) {
                return -EINVAL;
        }

        const struct FAT16_DirectoryEntries dentries = FAT16_get_all_dentries(parent);
        if (!dentries.dentries) {
                return -ENOENT; // why would that happen?
        }

        for (int i = 0; i < dentries.count; ++i) {
                struct FAT16_DirectoryEntry *dirent = &dentries.dentries[i];
                char buf[16];
                FAT16_decode_entry_name(dirent, buf);
                if (strcasecmp(buf, file->name) == 0) {
                        invalidate_cluster_chain((struct FAT16_SuperBlock *) inode->vfs_inode.i_sb,
                                                 dirent->first_cluster
                        );

                        // TODO: support LFN, change all entries to start with 0xe5
                        dirent->filename[0] = 0xe5;

                        struct File parent_wrapper = {.f_inode = (struct VFS_Inode *) parent};
                        FAT16_write(&parent_wrapper,
                                    dentries.dentries,
                                    dentries.count * sizeof(struct FAT16_DirectoryEntry),
                                    0
                        );

                        rc = 0;
                }
        }

        kfree(dentries.dentries);
        struct File file_wrapper = {.f_inode = file->inode};
        FAT16_close(&file_wrapper);
        return rc;
}


static struct FAT16_BootRecord read_boot_sector(const uint32_t block_number, const struct HardDriveOperations *hd_op) {
        char buf[512];
        hd_op->read_block(block_number, 512, buf);

        const struct FAT16_BootRecord boot_record = *(struct FAT16_BootRecord *) buf;

        return boot_record;
}

static unsigned int disk_num = 0;

struct Dentry *FAT16_mount(
        const struct Dentry *parent_dir, const uint32_t block_number, const struct HardDriveOperations *hd_op
) {
        // static operations struct for future inode use
        i_op = kmalloc(sizeof(*i_op));
        i_op->lookup = FAT16_lookup;
        typedef int (*create_fn)(struct VFS_Inode *, struct Dentry *, uint16_t);
        i_op->create = (create_fn) FAT16_create_file;
        typedef int (*unlink_fn)(struct VFS_Inode *, struct Dentry *);
        i_op->unlink = (unlink_fn) FAT16_delete_file;

        i_fop = kmalloc(sizeof(*i_fop));
        i_fop->read = FAT16_read;
        i_fop->write = FAT16_write;
        i_fop->readdir = FAT16_readdir;
        i_fop->close = FAT16_close;

        //filesystem structure
        struct FAT16_SuperBlockOperations *sb_op = kmalloc(sizeof(*sb_op));
        sb_op->s_op.alloc_inode = FAT16_alloc_inode;
        sb_op->s_op.destroy_inode = FAT16_destroy_inode;
        sb_op->hd_op = *hd_op;

        struct FAT16_SuperBlock *sb = kmalloc(sizeof(*sb));
        sb->sb.name = "fat16";
        sb->sb.s_op = (struct SuperBlockOperations *) sb_op;

        const auto boot_record = read_boot_sector(block_number, hd_op);
        memcpy(&sb->boot_record, &boot_record, sizeof(boot_record));
        sb->fat_first_sector = block_number + boot_record.reserved_sectors;
        sb_op->hd_op.read_block(sb->fat_first_sector, 512, (char *) sb->FAT_sector_cache);

        struct FAT16_Inode *root_inode = (struct FAT16_Inode *) FAT16_alloc_inode((struct SuperBlock *) sb);
        root_inode->vfs_inode.i_mode = S_IFDIR;
        root_inode->vfs_inode.parent = parent_dir->inode;
        root_inode->vfs_inode.i_fop = i_fop;
        root_inode->vfs_inode.i_op = i_op;
        root_inode->absolute_first_sector = block_number
                                            + boot_record.reserved_sectors
                                            + boot_record.FAT_copies * boot_record.sectors_per_FAT;
        root_inode->vfs_inode.i_size = boot_record.max_root_dentries * 32;

        sb->data_region_start = root_inode->first_cluster + (
                                        boot_record.max_root_dentries * 32 / boot_record.bytes_per_sector);

        struct Dentry *root = kmalloc(sizeof(*root));
        root->name = "/";
        root->inode = (struct VFS_Inode *) root_inode;
        root->sb = &sb->sb;

        sb->sb.s_root = root;


        //new Dentry in root
        char name[6] = "disk";
        char num[4] = {};
        strcat(name, itoa((int) disk_num, num, 10));
        disk_num += 1;

        struct Dentry parent_dir_entry = {.name = name, .inode = (struct VFS_Inode *) root_inode};
        parent_dir->inode->i_op->create(parent_dir->inode, &parent_dir_entry, S_IFDIR | 0755);


        return root;
}


int FAT16_decode_entry_name(const struct FAT16_DirectoryEntry *entry, char *buf) {
        char name[8] = {};
        memcpy(name, entry->filename, 8);
        char extension[3] = {};
        memcpy(extension, entry->extension, 3);

        int name_last_char = 0;
        for (int i = 0; i < 8; ++i) {
                if (name[i] == 0x20) {
                        break;
                }

                buf[i] = name[i];
                name_last_char += 1;
        }

        if (extension[0] != 0x20) {
                buf[name_last_char] = '.';
                name_last_char += 1;

                for (int i = 0; i < 3; ++i) {
                        if (extension[i] == 0x20) {
                                break;
                        }

                        buf[name_last_char] = extension[i];
                        name_last_char += 1;
                }
        }
        buf[name_last_char] = 0;


        return 0;
}

int FAT16_encode_entry_name(const char *name, struct FAT16_DirectoryEntry *entry) {
        //todo: SFN
        char *tmp_str = kmalloc(strlen(name) + 1);
        if (!tmp_str) {
                return -ENOMEM;
        }
        for (int i = 0; i < strlen(name) + 1; ++i) {
                tmp_str[i] = toupper(name[i]);;
        }
        tmp_str[strlen(name)] = 0;

        memset(entry, 0x20, 11); // all names in FAT16 are 8+3, for shorter names remaining characters are 0x20

        const char *dot = strchr(tmp_str, '.');
        const size_t filename_len = dot ? dot - tmp_str : strlen(name);
        const size_t write_filename_len = filename_len > 8 ? 8 : filename_len;
        memcpy(entry->filename, tmp_str, write_filename_len);

        const size_t extension_len = dot ? strlen(dot + 1): 0;
        memcpy(entry->extension, dot + 1, extension_len);

        kfree(tmp_str);
        return 0;
}
