//              ---- names.c ----
// this source code (making up part of the ISO9660 driver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// What files are called. ISO 9660's own names are short, and all capitals. Discs from Linux usually
// have Rock Ridge as well: its names (and links, and so on) are in extra parts of each record. Those
// from Windows have Joliet: another set of directories, with long names

#include "string.h"
#include "time.h"

#include "iso.h"

// The name of the directory itself, and the one that it's in
static bool is_dot(const iso_record *record){
	return record->name_length == 1 && (record->name[0] == 0 || record->name[0] == 1);
}

static char small(char c){
	return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

bool iso_same_name(const iso_disk *iso, const char *ours, const char *name, size_t length){
	if(strlen(ours) != length){
		return false;
	}
	for(size_t i = 0; i < length; i++){
		const bool same = (iso->names == names_rock_ridge) ? ours[i] == name[i] : small(ours[i]) == small(name[i]);
		if(!same){
			return false;
		}
	}
	return true;
}

// What's after the ';' is its version, which is always 1
static void end_name(char *name){
	char *version = strrchr(name, ';');
	if(version != NULL && version != name){
		*version = '\0';
	}
	const size_t length = strlen(name);
	if(length > 1 && name[length - 1] == '.'){
		name[length - 1] = '\0'; // (it doesn't have anything after its dot)
	}
}

static void plain_name(const iso_record *record, char to[NAME_SPACE]){
	for(size_t i = 0; i < record->name_length; i++){
		to[i] = small(record->name[i]);
	}
	to[record->name_length] = '\0';
	end_name(to);
}

static void joliet_name(const iso_record *record, char to[NAME_SPACE]){
	const u8 *from = (const u8 *)record->name;
	size_t at = 0;
	for(size_t i = 0; i + 1 < record->name_length && at + 5 < NAME_SPACE; i += 2){
		u32 c = from[i] << 8 | from[i + 1];
		if(c >= 0xD800 && c < 0xDC00 && i + 3 < record->name_length){ // (it's in two)
			c = 0x10000 + ((c - 0xD800) << 10) + ((from[i + 2] << 8 | from[i + 3]) & 0x3FF);
			i += 2;
			to[at++] = 0xF0 | c >> 18;
			to[at++] = 0x80 | (c >> 12 & 0x3F);
			to[at++] = 0x80 | (c >> 6 & 0x3F);
		}else if(c >= 0x800){
			to[at++] = 0xE0 | c >> 12;
			to[at++] = 0x80 | (c >> 6 & 0x3F);
		}else if(c >= 0x80){
			to[at++] = 0xC0 | c >> 6;
		}else{
			to[at++] = c;
			continue;
		}
		to[at++] = 0x80 | (c & 0x3F);
	}
	to[at] = '\0';
	end_name(to);
}

static bool is_type(const iso_extra *extra, const char *type){
	return memcmp(extra->type, type, 2) == 0;
}

// A number in one of the parts, at a place in its data
static u32 number_at(const iso_extra *extra, size_t at){
	iso_u32 n;
	memcpy(&n, &extra->data[at], sizeof(n));
	return iso_number(n);
}

// A directory that was too deep is somewhere else. Its size is in its own record for itself
static bool use_moved(iso_disk *iso, iso_file *file, u32 start){
	const iso_record *own = (const iso_record *)iso_sector(iso, start);
	if(own == NULL){
		return false;
	}
	file->start = start;
	file->size = iso_number(own->size);
	file->directory = true;
	return true;
}

// Rock Ridge's flags for each part of where a link goes
#define PART_MORE 1 // the next one's the rest of this name
#define PART_HERE 2 // "."
#define PART_UP 4 // ".."
#define PART_ROOT 8 // (it starts with "/")

static bool add(iso_file *file, const void *text, size_t length){
	if(length >= sizeof(file->to) - file->to_length){
		return false;
	}
	memcpy(&file->to[file->to_length], text, length);
	file->to_length += length;
	return true;
}

// Add these to where a link goes. false: it's too long, or doesn't make sense
static bool add_to_link(iso_file *file, const u8 *parts, size_t length){
	for(size_t i = 0; i + 2 <= length; i += 2 + parts[i + 1]){
		const u8 flags = parts[i], size = parts[i + 1];
		if(size > length - i - 2){
			return false;
		}
		const bool slash = file->to_length > 0 && !file->more && file->to[file->to_length - 1] != '/';
		if((slash && !add(file, "/", 1))
		   || !((flags & PART_ROOT) ? add(file, "/", 1) : (flags & PART_UP) ? add(file, "..", 2) : (flags & PART_HERE) ? add(file, ".", 1)
		   : add(file, &parts[i + 2], size))){
			return false;
		}
		file->more = (flags & PART_MORE) != 0;
	}
	return true;
}

// Look at all of the parts. (One of them can say that there are more in another sector)
static bool rock_ridge(iso_disk *iso, const iso_record *record, u32 skip, iso_file *file, size_t *name_length){
	u8 parts[SECTOR];
	const u32 before = sizeof(iso_record) + record->name_length, at = before + (before & 1) + skip;
	u32 length = (record->length > at) ? record->length - at : 0;
	memcpy(parts, (const u8 *)record + at, length);
	for(int areas = 0; length > 0 && areas < 16; areas++){
		u32 next = 0, next_at = 0, next_length = 0;
		for(u32 i = 0; i + sizeof(iso_extra) <= length; ){
			const iso_extra *extra = (const iso_extra *)&parts[i];
			if(extra->length < sizeof(iso_extra) || extra->length > length - i || is_type(extra, "ST")){
				break;
			}
			const size_t data = extra->length - sizeof(iso_extra);
			if(is_type(extra, "NM") && data >= 1 && !(extra->data[0] & 0x06)){ // (not "." or "..")
				const size_t more = (*name_length + data - 1 < NAME_SPACE) ? data - 1 : NAME_SPACE - 1 - *name_length;
				memcpy(&file->name[*name_length], &extra->data[1], more);
				*name_length += more;
				file->name[*name_length] = '\0';
			}else if(is_type(extra, "SL")){
				file->link = true;
				file->odd = file->odd || data < 1 || !add_to_link(file, &extra->data[1], data - 1);
			}else if(is_type(extra, "ZF")){
				file->odd = true; // (it's compressed)
			}else if(is_type(extra, "RE")){
				file->hidden = true;
			}else if(is_type(extra, "CL") && data >= 8 && !use_moved(iso, file, number_at(extra, 0))){
				return false;
			}else if(is_type(extra, "CE") && data >= 24){
				next = number_at(extra, 0);
				next_at = number_at(extra, 8);
				next_length = number_at(extra, 16);
			}
			i += extra->length;
		}
		length = 0;
		if(next != 0 && next_at < SECTOR && next_length <= SECTOR - next_at){
			const u8 *from = iso_sector(iso, next);
			if(from == NULL){
				return false;
			}
			length = next_length;
			memcpy(parts, from + next_at, length);
		}
	}
	return true;
}

// (it's from 1900, and the last is the time zone in quarters of an hour)
static u32 get_time_of(const u8 from[7]){
	struct tm t = {
		.tm_year = from[0],
		.tm_mon = (int)from[1] - 1,
		.tm_mday = from[2],
		.tm_hour = from[3],
		.tm_min = from[4],
		.tm_sec = from[5],
	};
	return (from[0] < 70 || from[1] == 0) ? 0 : (u32)(mktime(&t) - (s8)from[6] * 15 * 60);
}

bool iso_about(iso_disk *iso, const iso_record *from, iso_file *file){
	// (what it's in might not be kept while we look at others)
	union {
		iso_record record;
		u8 data[256];
	} copy;
	memcpy(&copy, from, from->length);
	const iso_record *record = &copy.record;
	*file = (iso_file){
		.time = get_time_of(record->time),
		.start = iso_number(record->start) + record->attr_length,
		.size = iso_number(record->size),
		.directory = (record->flags & FLAG_DIRECTORY) != 0,
		.odd = record->unit_size != 0 || record->gap != 0,
		.hidden = is_dot(record),
	};
	if(file->hidden){
		return true;
	}
	size_t length = 0;
	if(iso->names == names_rock_ridge && !rock_ridge(iso, record, iso->skip, file, &length)){
		return false;
	}
	if(length > 0){
		return true;
	}
	if(iso->names == names_joliet){
		joliet_name(record, file->name);
	}else{
		plain_name(record, file->name);
	}
	return true;
}

// The root directory's first record, which is for itself, starts its extra part with this
bool iso_find_rock_ridge(iso_disk *iso){
	const iso_record *own = (const iso_record *)iso_sector(iso, iso->root);
	if(own == NULL || own->length < sizeof(iso_record) + 1 + 7){
		return false;
	}
	const iso_extra *extra = (const iso_extra *)((const u8 *)own + sizeof(iso_record) + 1);
	if(!is_type(extra, "SP") || extra->length != 7 || extra->data[0] != 0xBE || extra->data[1] != 0xEF){
		return false;
	}
	// (that means there could be some, but not whose. Files have a name if it's Rock Ridge's)
	iso->skip = extra->data[2];
	const u8 *sector = (const u8 *)own;
	for(u32 at = 0; at + sizeof(iso_record) < SECTOR && at < iso->root_size; ){
		const iso_record *record = (const iso_record *)(sector + at);
		if(record->length < sizeof(iso_record) || record->length > SECTOR - at){
			break;
		}
		if(!is_dot(record)){
			iso_file file = { 0 };
			size_t length = 0;
			return rock_ridge(iso, record, iso->skip, &file, &length) && length > 0;
		}
		at += record->length;
	}
	return true; // (there's nothing in it, so it doesn't matter)
}
