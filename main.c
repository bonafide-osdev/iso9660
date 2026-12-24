//              ---- main.c ----
// this source code (making up part of the ISO9660 driver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// A driver for ISO 9660, which is what CDs have

#include "stdio.h"
#include "stdlib.h"
#include "string.h"

#include "iso.h"

u32 iso_number(iso_u32 n){
	return n.little[0] | n.little[1] << 8 | n.little[2] << 16 | (u32)n.little[3] << 24;
}

const u8 *iso_sector(iso_disk *iso, u32 sector){
	const u32 each = SECTOR / iso->disk->block_size;
	size_t old = 0;
	for(size_t i = 0; i < CACHED; i++){
		if(iso->cache[i].here && iso->cache[i].sector == sector){
			iso->cache[i].last_use = ++iso->uses;
			return iso->cache[i].data;
		}
		if(iso->cache[i].last_use < iso->cache[old].last_use){
			old = i;
		}
	}
	iso->cache[old].here = fs_disk_read(iso->disk, (u64)sector * each, each, iso->cache[old].data);
	iso->cache[old].sector = sector;
	iso->cache[old].last_use = ++iso->uses;
	return iso->cache[old].here ? iso->cache[old].data : NULL;
}

bool iso_read_bytes(iso_disk *iso, u64 at, void *to, u32 length){
	const u32 each = SECTOR / iso->disk->block_size;
	for(u32 done = 0, some; done < length; done += some){
		const u32 sector = (at + done) / SECTOR, skip = (at + done) % SECTOR, left = length - done;
		if(skip == 0 && left >= SECTOR){
			// As many whole ones as there are
			some = left / SECTOR * SECTOR;
			if(!fs_disk_read(iso->disk, (u64)sector * each, left / SECTOR * each, (char *)to + done)){
				return false;
			}
			continue;
		}
		const u8 *data = iso_sector(iso, sector);
		if(data == NULL){
			return false;
		}
		some = (left < SECTOR - skip) ? left : SECTOR - skip;
		memcpy((char *)to + done, data + skip, some);
	}
	return true;
}

static bool is_descriptor(const iso_descriptor *d){
	return memcmp(d->id, "CD001", sizeof(d->id)) == 0 && d->version == 1;
}

static bool is_ours(const fs_disk *disk, const void *data, char label[16]){
	const iso_descriptor *d = data;
	if(SECTOR % disk->block_size != 0 || !is_descriptor(d)){
		return false;
	}
	if(d->type == DESCRIPTOR_PRIMARY){
		memcpy(label, d->volume_id, 15);
		for(size_t i = 15; i > 0 && (label[i - 1] == ' ' || label[i - 1] == '\0'); i--){
			label[i - 1] = '\0';
		}
	}
	return true;
}

static void use_root(iso_disk *iso, const iso_descriptor *d){
	const iso_record *root = (const iso_record *)d->root;
	iso->root = iso_number(root->start) + root->attr_length;
	iso->root_size = iso_number(root->size);
}

// Its names are in one of three sorts of UTF-16, but they're all the same to us
static bool is_joliet(const iso_descriptor *d){
	return d->type == DESCRIPTOR_JOLIET && d->escapes[0] == '%' && d->escapes[1] == '/'
		&& (d->escapes[2] == '@' || d->escapes[2] == 'C' || d->escapes[2] == 'E');
}

static bool start(fs_disk *disk){
	static const char *const names[] = { "plain", "Joliet's", "Rock Ridge's" };
	iso_disk *iso = calloc(1, sizeof(*iso));
	iso_descriptor joliet = { 0 };
	bool found = false;
	if(iso == NULL){
		return false;
	}
	iso->disk = disk;
	for(u32 i = FIRST_DESCRIPTOR; i < FIRST_DESCRIPTOR + 32; i++){
		const iso_descriptor *d = (const iso_descriptor *)iso_sector(iso, i);
		if(d == NULL || !is_descriptor(d) || d->type == DESCRIPTOR_END){
			break;
		}
		if(d->type == DESCRIPTOR_PRIMARY && !found && (d->sector_size.little[0] | d->sector_size.little[1] << 8) == SECTOR){
			use_root(iso, d);
			found = true;
		}else if(is_joliet(d)){
			joliet = *d;
		}
	}
	if(!found){
		printf("ISO9660: it has no directory that we can use\n");
		free(iso);
		return false;
	}
	if(iso_find_rock_ridge(iso)){
		iso->names = names_rock_ridge;
	}else if(joliet.type == DESCRIPTOR_JOLIET){
		iso->names = names_joliet;
		use_root(iso, &joliet);
	}
	disk->fs = iso;
	printf("ISO9660: found a disc, and its names are %s\n", names[iso->names]);
	return true;
}

static void stop(fs_disk *disk){
	free(disk->fs);
}

int main(void){
	static const fs_driver driver = {
		.name = "ISO9660",
		.type = "iso9660",
		.check_at = FIRST_DESCRIPTOR * SECTOR,
		.check_size = sizeof(iso_descriptor),
		.is_ours = is_ours,
		.start = start,
		.stop = stop,
		.read = iso_read,
		.list = iso_list,
	};
	return fs_driver_main(&driver);
}
