/* Copyright 2026 the Arx Libertatis 3DS port authors.
 * SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef ARX_PLATFORM_CTR_CTRHANG_H
#define ARX_PLATFORM_CTR_CTRHANG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Diagnostic only: a separate thread records a main-thread stall in sdmc:/arx-stall.txt.
 * Scope names must have static lifetime. No file access or allocation on the hot path. */
void ctrHangStart(void);
void ctrHangStop(void);
void ctrHangHeartbeat(void);
void ctrHangScopeBegin(const char * tag);
void ctrHangScopeEnd(void);
void ctrHangScriptBegin(const char * entity, const char * event, int overriding, size_t position);
void ctrHangScriptPosition(size_t position);
void ctrHangScriptEnd(void);

#ifdef __cplusplus
}

class CtrHangScriptScope {
public:

	CtrHangScriptScope(const char * entity, const char * event, int overriding, size_t position) {
		ctrHangScriptBegin(entity, event, overriding, position);
	}
	~CtrHangScriptScope() { ctrHangScriptEnd(); }
	CtrHangScriptScope(const CtrHangScriptScope &) = delete;
	CtrHangScriptScope & operator=(const CtrHangScriptScope &) = delete;

};
#endif // __cplusplus

#endif // ARX_PLATFORM_CTR_CTRHANG_H
