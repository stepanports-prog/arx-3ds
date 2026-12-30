/* Copyright 2026 the Arx Libertatis 3DS port authors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "platform/ctr/CtrSystem.h"
#include "platform/ctr/CtrDspImage.h"

#include <3ds.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static bool ctrDspCheckHash(const unsigned char * data, size_t size, const unsigned char * expected) {
	u8 hash[32];
	return R_SUCCEEDED(FSUSER_UpdateSha256Context(data, (u32)size, hash)) && !memcmp(hash, expected, sizeof(hash));
}

static unsigned char * ctrDspReadHomeMenu(u64 title, size_t * size) {
	u32 archivePath[] = { (u32)title, (u32)(title >> 32), MEDIATYPE_NAND, 0 };
	/* Content index 0, ExeFS, .code. FS decrypts the installed content while reading. */
	u32 filePath[] = { 0, 0, 2, 0x646f632e, 0x65 };
	Handle file;
	Result rc = FSUSER_OpenFileDirectly(&file, ARCHIVE_SAVEDATA_AND_CONTENT,
	                                  (FS_Path){ PATH_BINARY, sizeof(archivePath), archivePath },
	                                  (FS_Path){ PATH_BINARY, sizeof(filePath), filePath }, FS_OPEN_READ, 0);
	if(R_FAILED(rc)) {
		return NULL;
	}
	u64 length = 0;
	unsigned char * code = NULL;
	if(R_SUCCEEDED(FSFILE_GetSize(file, &length)) && length >= CTR_DSP_HEADER_SIZE && length <= CTR_DSP_CODE_LIMIT) {
		code = malloc((size_t)length);
		if(code) {
			u32 count = 0;
			rc = FSFILE_Read(file, &count, 0, code, (u32)length);
			if(R_FAILED(rc) || count != length) {
				free(code);
				code = NULL;
			}
		}
	}
	FSFILE_Close(file);
	*size = code ? (size_t)length : 0;
	return code;
}

static bool ctrDspWriteComponent(const unsigned char * firm, size_t size) {
	/* A failed or interrupted write must never leave a partial dspfirm.cdc. */
	FS_Archive sd;
	if(R_FAILED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
		return false;
	}
	FS_Path temporary = fsMakePath(PATH_ASCII, "/3ds/arx-dspfirm.tmp");
	Handle file;
	bool ok = R_SUCCEEDED(FSUSER_OpenFile(&file, sd, temporary, FS_OPEN_CREATE | FS_OPEN_WRITE, 0));
	if(ok) {
		u32 written = 0;
		ok = R_SUCCEEDED(FSFILE_SetSize(file, size))
		     && R_SUCCEEDED(FSFILE_Write(file, &written, 0, firm, (u32)size, FS_WRITE_FLUSH))
		     && written == size;
		Result closed = FSFILE_Close(file);
		ok = ok && R_SUCCEEDED(closed);
	}
	if(ok) {
		/* FS rename refuses an existing destination; never replace somebody else's dump. */
		ok = R_SUCCEEDED(FSUSER_RenameFile(sd, temporary, sd, fsMakePath(PATH_ASCII, "/3ds/dspfirm.cdc")));
	}
	if(!ok) {
		FSUSER_DeleteFile(sd, temporary);
	}
	FSUSER_CloseArchive(sd);
	return ok;
}

bool ctrEnsureDspFirmware(void) {
	static bool attempted = false;
	struct stat info;
	if(stat("sdmc:/3ds/dspfirm.cdc", &info) == 0) {
		return true; /* Preserve existing dumps, including the emulator's placeholder. */
	}
	if(errno != ENOENT || attempted) {
		return false;
	}
	attempted = true;
	ctrTraceEvent("dsp: firmware missing, extracting from installed HOME Menu");
	if(mkdir("sdmc:/3ds", 0777) != 0 && errno != EEXIST) {
		ctrTraceEvent("dsp: cannot create SD directory; continuing without sound");
		return false;
	}
	/* Regional HOME Menu title IDs: USA, Japan, Europe, China, Korea, Taiwan. */
	static const u64 titles[] = {
		0x0004003000008f02ULL, 0x0004003000008202ULL, 0x0004003000009802ULL,
		0x000400300000a102ULL, 0x000400300000a902ULL, 0x000400300000b102ULL
	};
	for(size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
		size_t size = 0, firmSize = 0;
		unsigned char * code = ctrDspReadHomeMenu(titles[i], &size);
		if(!code) {
			continue;
		}
		const unsigned char * firm = ctrDspFindComponent(code, size, ctrDspCheckHash, &firmSize);
		if(!firm) {
			size_t expanded = ctrDspExpandedSize(code, size);
			if(expanded) {
				unsigned char * buffer = realloc(code, expanded);
				if(buffer) {
					code = buffer;
					if(ctrDspExpandCode(code, size, expanded)) {
						firm = ctrDspFindComponent(code, expanded, ctrDspCheckHash, &firmSize);
					}
				}
			}
		}
		bool saved = firm && ctrDspWriteComponent(firm, firmSize);
		free(code);
		if(saved) {
			ctrTraceEvent("dsp: verified firmware saved to sdmc:/3ds/dspfirm.cdc");
			return true;
		}
	}
	ctrTraceEvent("dsp: automatic extraction unavailable; use Rosalina > Miscellaneous > Dump DSP firmware");
	return false;
}
