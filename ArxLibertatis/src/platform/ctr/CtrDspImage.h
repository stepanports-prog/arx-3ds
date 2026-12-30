/* Copyright 2026 the Arx Libertatis 3DS port authors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ARX_PLATFORM_CTR_CTRDSPIMAGE_H
#define ARX_PLATFORM_CTR_CTRDSPIMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Format references (independent implementation, no firmware bytes included):
 * https://github.com/zoogie/DSP1/blob/master/source/main.c
 * https://github.com/LumaTeam/Luma3DS/blob/master/sysmodules/rosalina/source/menus/miscellaneous.c
 */
#define CTR_DSP_CODE_LIMIT (16u * 1024u * 1024u)
#define CTR_DSP_HEADER_SIZE 0x300u

static inline uint32_t ctrDspRead32(const unsigned char * p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ExeFS .code uses backwards LZSS (BLZ), not the forward LZ formats in libctru. */
static inline size_t ctrDspExpandedSize(const unsigned char * code, size_t size) {
	if(size < 8 || size > CTR_DSP_CODE_LIMIT) {
		return 0;
	}
	uint32_t footer = ctrDspRead32(code + size - 8);
	size_t region = footer & 0xffffffu, header = footer >> 24;
	size_t extra = ctrDspRead32(code + size - 4);
	if(header < 8 || header > region || region > size || !extra || extra > CTR_DSP_CODE_LIMIT - size) {
		return 0;
	}
	return size + extra;
}

/* Caller reserves ctrDspExpandedSize bytes, retaining the original compressed prefix. */
static inline bool ctrDspExpandCode(unsigned char * code, size_t size, size_t capacity) {
	size_t expanded = ctrDspExpandedSize(code, size);
	if(!expanded || capacity < expanded) {
		return false;
	}
	uint32_t footer = ctrDspRead32(code + size - 8);
	size_t stop = size - (footer & 0xffffffu);
	size_t input = size - (footer >> 24), output = expanded;
	while(input > stop) {
		unsigned int control = code[--input];
		for(unsigned int bit = 0; bit < 8 && input > stop; bit++, control <<= 1) {
			if(control & 0x80) {
				if(input - stop < 2) {
					return false;
				}
				input -= 2;
				unsigned int token = code[input] | ((unsigned int)code[input + 1] << 8);
				size_t length = (token >> 12) + 3, distance = (token & 0xfffu) + 3;
				if(length > output - stop) {
					return false;
				}
				for(size_t i = 0; i < length; i++) {
					--output;
					if(output < input || distance >= expanded - output) {
						/* Source must already be decoded; do not read unwritten tail bytes. */
						return false;
					}
					code[output] = code[output + distance];
				}
			} else {
				if(output <= stop || output < input) {
					return false;
				}
				code[--output] = code[--input];
			}
		}
	}
	return output == stop;
}

typedef bool (*CtrDspHashCheck)(const unsigned char * data, size_t size, const unsigned char * hash);

/* Accept a complete DSP1 component only when every declared segment hash matches. */
static inline size_t ctrDspComponentSize(const unsigned char * firm, size_t available, CtrDspHashCheck check) {
	if(available < CTR_DSP_HEADER_SIZE || memcmp(firm + 0x100, "DSP1", 4)) {
		return 0;
	}
	size_t size = ctrDspRead32(firm + 0x104);
	unsigned int segments = firm[0x10e];
	if(size < CTR_DSP_HEADER_SIZE || size > 0x10000 || size > available || !segments || segments > 10) {
		return 0;
	}
	for(unsigned int i = 0; i < segments; i++) {
		const unsigned char * header = firm + 0x120 + i * 0x30;
		size_t offset = ctrDspRead32(header), length = ctrDspRead32(header + 8);
		if(offset < CTR_DSP_HEADER_SIZE || offset > size || !length || length > size - offset
		   || !check(firm + offset, length, header + 0x10)) {
			return 0;
		}
	}
	return size;
}

static inline const unsigned char * ctrDspFindComponent(const unsigned char * code, size_t size,
                                                       CtrDspHashCheck check, size_t * firmSize) {
	*firmSize = 0;
	for(size_t i = 0x100; i + 4 <= size; i++) {
		if(!memcmp(code + i, "DSP1", 4)) {
			size_t length = ctrDspComponentSize(code + i - 0x100, size - (i - 0x100), check);
			if(length) {
				*firmSize = length;
				return code + i - 0x100;
			}
		}
	}
	return NULL;
}

#endif
