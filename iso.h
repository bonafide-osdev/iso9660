//              ---- iso.h ----
// this source code (making up part of the ISO9660 driver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

#ifndef iso_h
#define iso_h

#include "sys/types.h"
#include "vfs/driver.h"

#define SECTOR 2048 // (of a CD. What we're reading could have smaller ones, if it's a copy of one)
#define FIRST_DESCRIPTOR 16 // where they start, in those

// Numbers are here twice: with the smallest byte first, and then last. We use the first
typedef struct {
	u8 little[4];
	u8 big[4];
} iso_u32;

typedef struct {
	u8 little[2];
	u8 big[2];
} iso_u16;

// Something in a directory. Its name is after this, and then (at an even place) there can be more
// about it, if the disc has Rock Ridge
typedef struct {
	u8 length; // (0: there are no more in this sector)
	u8 attr_length;
	iso_u32 start; // which sector it starts in
	iso_u32 size; // in bytes
	u8 time[7];
	u8 flags;
	u8 unit_size; // (if it's interleaved with something, which nobody does)
	u8 gap;
	iso_u16 volume;
	u8 name_length;
	char name[];
} iso_record;

#define FLAG_DIRECTORY 0x02
#define FLAG_MORE 0x80 // the next record has more of the same file

#define DESCRIPTOR_PRIMARY 1
#define DESCRIPTOR_JOLIET 2 // (or something else, if its escapes aren't one of Joliet's)
#define DESCRIPTOR_END 255

typedef struct {
	u8 type;
	char id[5]; // "CD001"
	u8 version;
	u8 flags;
	char system_id[32];
	char volume_id[32]; // what it's called
	u8 unused[8];
	iso_u32 sectors;
	char escapes[32]; // how its names are written
	iso_u16 volumes;
	iso_u16 volume;
	iso_u16 sector_size;
	iso_u32 path_table_size;
	u8 path_tables[16];
	u8 root[34]; // the root directory's iso_record
} iso_descriptor;

// Rock Ridge's extra parts of a record each start with this
typedef struct {
	char type[2];
	u8 length;
	u8 version;
	u8 data[];
} iso_extra;

typedef enum {
	names_plain, // "NAME.TXT;1"
	names_joliet, // in UTF-16
	names_rock_ridge, // the same as they were on Linux
} iso_names;

#define NAME_SPACE 256
#define CACHED 8

typedef struct {
	fs_disk *disk;
	iso_names names;
	u32 skip; // how much of each record's extra part isn't Rock Ridge's
	u32 root; // where the root directory is
	u32 root_size;
	struct { // (not of what's in files)
		bool here;
		u32 sector;
		u32 last_use;
		u8 data[SECTOR];
	} cache[CACHED];
	u32 uses;
} iso_disk;

typedef struct {
	u32 start;
	u64 size;
	u32 time; // when it was last changed, in seconds from the start of 1970
	bool directory;
	bool hidden; // it's somewhere else, really
	bool odd; // we can't read it
	bool link; // (a symbolic one)
	bool more; // (there's more of the last part of where it goes)
	size_t to_length;
	char to[NAME_SPACE]; // where it goes
	char name[NAME_SPACE];
} iso_file;

// from main.c
u32 iso_number(iso_u32 number);
const u8 *iso_sector(iso_disk *iso, u32 sector); // (until some others have been read.) NULL: it can't be
bool iso_read_bytes(iso_disk *iso, u64 at, void *to, u32 length);

// from names.c
// What's a file called, and what else is there about it ? false: the disc can't be read
bool iso_about(iso_disk *iso, const iso_record *record, iso_file *file);
bool iso_find_rock_ridge(iso_disk *iso); // does it have that ?
bool iso_same_name(const iso_disk *iso, const char *ours, const char *name, size_t length);

// from files.c
vfs_file_status iso_read(fs_disk *disk, const char *path, u64 offset, void *to, u32 *count, u64 *size);
int iso_list(fs_disk *disk, const char *path, size_t first, vfs_file_entry *to, size_t max);

_Static_assert(sizeof(iso_record) == 33, "a record is 33 bytes, without its name");
_Static_assert(sizeof(iso_descriptor) == 190, "the root directory's record is 156 bytes into a descriptor");

#endif
