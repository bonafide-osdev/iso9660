//              ---- files.c ----
// this source code (making up part of the ISO9660 driver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// Finding and reading files

#include "string.h"

#include "iso.h"

// Going through a directory
typedef struct {
	u32 start;
	u32 size;
	u32 at;
	bool failed; // couldn't it be read ?
} iso_walk;

// Get the next record. NULL: that's all
static const iso_record *next_record(iso_disk *iso, iso_walk *walk){
	while(walk->at < walk->size){
		const u32 skip = walk->at % SECTOR;
		const u8 *sector = iso_sector(iso, walk->start + walk->at / SECTOR);
		if(sector == NULL){
			walk->failed = true;
			return NULL;
		}
		const iso_record *record = (const iso_record *)(sector + skip);
		if(record->length == 0){
			walk->at += SECTOR - skip; // (they're never in two sectors)
			continue;
		}
		if(record->length <= sizeof(iso_record) || record->length > SECTOR - skip
		   || record->name_length > record->length - sizeof(iso_record)){
			walk->failed = true;
			return NULL;
		}
		walk->at += record->length;
		return record;
	}
	return NULL;
}

// Get the next file, or directory. false: that's all
static bool next_file(iso_disk *iso, iso_walk *walk, iso_file *file){
	const iso_record *record;
	while((record = next_record(iso, walk)) != NULL){
		bool more = (record->flags & FLAG_MORE) != 0;
		if(!iso_about(iso, record, file)){
			walk->failed = true;
			return false;
		}
		// (it can be too big for one record's size)
		while(more && (record = next_record(iso, walk)) != NULL){
			more = (record->flags & FLAG_MORE) != 0;
			file->odd = file->odd || iso_number(record->start) != file->start + file->size / SECTOR || file->size % SECTOR != 0;
			file->size += iso_number(record->size);
		}
		if(!file->hidden && file->name[0] != '\0' && strchr(file->name, '/') == NULL){
			return true;
		}
	}
	return false;
}

// Returns 1: it's there, 0: it isn't, -1: we can't find out
static int find(iso_disk *iso, const char *path, iso_file *file){
	const char *start = path;
	*file = (iso_file){ .start = iso->root, .size = iso->root_size, .directory = true };
	while(1){
		bool slash = false;
		while(*path == '/'){
			path++;
			slash = true;
		}
		if(*path == '\0'){
			return !slash || file->directory; // ("file/" isn't one)
		}
		const char *end = strchr(path, '/');
		const size_t length = (end != NULL) ? (size_t)(end - path) : strlen(path);
		if(!file->directory){
			return 0;
		}
		iso_walk walk = { .start = file->start, .size = file->size };
		bool found = false;
		while(!found && next_file(iso, &walk, file)){
			found = iso_same_name(iso, file->name, path, length);
		}
		if(!found){
			return walk.failed ? -1 : 0;
		}
		path += length;
		if(file->link && *path != '\0'){
			return (!file->odd && fs_link(path - start, file->to, file->to_length) == vfs_file_link) ? 0 : -1;
		}
	}
}

vfs_file_status iso_read(fs_disk *disk, const char *path, u64 offset, void *to, u32 *count, u64 *size){
	iso_disk *iso = disk->fs;
	iso_file file;
	const int found = find(iso, path, &file);
	if(found != 1){
		return (found == 0) ? vfs_file_not_found : vfs_file_error;
	}
	if(file.directory){
		return vfs_file_is_directory;
	}
	if(file.odd){
		return vfs_file_error;
	}
	if(file.link){
		return fs_link(strlen(path), file.to, file.to_length);
	}
	*size = file.size;
	const u64 left = (offset < file.size) ? file.size - offset : 0;
	*count = (left < *count) ? left : *count;
	return iso_read_bytes(iso, (u64)file.start * SECTOR + offset, to, *count) ? vfs_file_ok : vfs_file_error;
}

static void about(const iso_file *file, vfs_file_entry *entry){
	*entry = (vfs_file_entry){
		.size = file->directory ? 0 : file->link ? file->to_length : file->size,
		.directory = file->directory ? VFS_ENTRY_DIRECTORY : file->link ? VFS_ENTRY_LINK : VFS_ENTRY_FILE,
		.time = file->time,
	};
	strcpy(entry->name, file->name);
}

int iso_list(fs_disk *disk, const char *path, size_t first, vfs_file_entry *to, size_t max){
	iso_disk *iso = disk->fs;
	iso_file file;
	if(find(iso, path, &file) != 1){
		return -1;
	}
	if(file.link && (file.odd || fs_link(strlen(path), file.to, file.to_length) != vfs_file_link)){
		return -1;
	}
	if(!file.directory){
		if(first > 0 || max == 0){
			return 0;
		}
		about(&file, to);
		return 1;
	}
	iso_walk walk = { .start = file.start, .size = file.size };
	size_t count = 0;
	while(count < max && next_file(iso, &walk, &file)){
		if(first > 0){
			first--;
		}else{
			about(&file, &to[count++]);
		}
	}
	return count;
}
