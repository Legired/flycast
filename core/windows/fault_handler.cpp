/*
	This file is part of Flycast.

    Flycast is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    Flycast is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Flycast.  If not, see <https://www.gnu.org/licenses/>.
*/
#include "oslib/oslib.h"
#include "hw/sh4/dyna/blockmanager.h"
#include "hw/sh4/dyna/ngen.h"
#include "rend/TexCache.h"
#include "hw/mem/addrspace.h"
#include "hw/mem/mem_watch.h"
#include <windows.h>
#if !defined(LIBRETRO) && !defined(TARGET_UWP) && !defined(USE_BREAKPAD)
#include "dynlink.h"
#include "stdclass.h"
#include "version.h"
#include "log/InMemoryListener.h"
#include <dbghelp.h>
#include <atomic>
#include <ctime>
#include <io.h>
#endif

static PVOID vectoredHandler;
static LONG (WINAPI *prevExceptionHandler)(EXCEPTION_POINTERS *ep);
#ifndef LIBRETRO
const char *getThreadName();
#else
// TODO
static const char *getThreadName() {
	return "";
}
#endif

static void readContext(const EXCEPTION_POINTERS *ep, host_context_t &context)
{
#if defined(_M_AMD64)
	context.pc = ep->ContextRecord->Rip;
	context.rsp = ep->ContextRecord->Rsp;
	context.r9 = ep->ContextRecord->R9;
	context.rcx = ep->ContextRecord->Rcx;
#elif defined(_M_ARM)
	context.pc = ep->ContextRecord->Pc;
	context.reg[0] = ep->ContextRecord->R0;
	context.reg[1] = ep->ContextRecord->R1;
	context.reg[2] = ep->ContextRecord->R2;
	context.reg[3] = ep->ContextRecord->R3;
	context.reg[4] = ep->ContextRecord->R4;
	context.reg[5] = ep->ContextRecord->R5;
	context.reg[6] = ep->ContextRecord->R6;
	context.reg[7] = ep->ContextRecord->R7;
	context.reg[8] = ep->ContextRecord->R8;
	context.reg[9] = ep->ContextRecord->R9;
	context.reg[10] = ep->ContextRecord->R10;
	context.reg[11] = ep->ContextRecord->R11;
	context.reg[12] = ep->ContextRecord->R12;
	context.reg[13] = ep->ContextRecord->Sp;
	context.reg[14] = ep->ContextRecord->Lr;
#elif defined(_M_ARM64)
	context.pc = ep->ContextRecord->Pc;
	context.x0 = ep->ContextRecord->X0;
#elif defined(_M_IX86)
	context.pc = ep->ContextRecord->Eip;
	context.esp = ep->ContextRecord->Esp;
	context.eax = ep->ContextRecord->Eax;
	context.ecx = ep->ContextRecord->Ecx;
#endif
}

static void writeContext(EXCEPTION_POINTERS *ep, const host_context_t &context)
{
#if defined(_M_AMD64)
	ep->ContextRecord->Rip = context.pc;
	ep->ContextRecord->Rsp = context.rsp;
	ep->ContextRecord->R9 = context.r9;
	ep->ContextRecord->Rcx = context.rcx;
#elif defined(_M_ARM)
	ep->ContextRecord->Pc = context.pc;
	ep->ContextRecord->R0 = context.reg[0];
	ep->ContextRecord->R1 = context.reg[1];
	ep->ContextRecord->R2 = context.reg[2];
	ep->ContextRecord->R3 = context.reg[3];
	ep->ContextRecord->R4 = context.reg[4];
	ep->ContextRecord->R5 = context.reg[5];
	ep->ContextRecord->R6 = context.reg[6];
	ep->ContextRecord->R7 = context.reg[7];
	ep->ContextRecord->R8 = context.reg[8];
	ep->ContextRecord->R9 = context.reg[9];
	ep->ContextRecord->R10 = context.reg[10];
	ep->ContextRecord->R11 = context.reg[11];
	ep->ContextRecord->R12 = context.reg[12];
	ep->ContextRecord->Sp = context.reg[13];
	ep->ContextRecord->Lr = context.reg[14];
#elif defined(_M_ARM64)
	ep->ContextRecord->Pc = context.pc;
	ep->ContextRecord->X0 = context.x0;
#elif defined(_M_IX86)
	ep->ContextRecord->Eip = context.pc;
	ep->ContextRecord->Esp = context.esp;
	ep->ContextRecord->Eax = context.eax;
	ep->ContextRecord->Ecx = context.ecx;
#endif
}

#if !defined(LIBRETRO) && !defined(TARGET_UWP) && !defined(USE_BREAKPAD)
// Without Breakpad, a crash leaves nothing behind, Windows Error Reporting being often disabled on cabinets.
// So a minidump and the last log lines are written where flycast.log goes: in the write dir when set,
// else in the current dir.
static WinLibLoader dbghelpLib("dbghelp.dll");
static decltype(&MiniDumpWriteDump) miniDumpWriteDump;

static void writeCrashDump(EXCEPTION_POINTERS *ep)
{
	static std::atomic<bool> written;
	if (miniDumpWriteDump == nullptr || written.exchange(true))
		return;
	char name[64];
	const time_t now = time(nullptr);
	strftime(name, sizeof(name), "flycast-crash-%Y%m%d-%H%M%S", localtime(&now));
	const std::string path = get_write_dir() + name + "-" + std::to_string(GetCurrentProcessId());

	FILE *f = nowide::fopen((path + ".dmp").c_str(), "wb");
	if (f != nullptr)
	{
		MINIDUMP_EXCEPTION_INFORMATION info{ GetCurrentThreadId(), ep, FALSE };
		const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo
				| MiniDumpWithUnloadedModules);
		if (miniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), (HANDLE)_get_osfhandle(_fileno(f)),
				type, &info, nullptr, nullptr))
			ERROR_LOG(COMMON, "Crash dump written to %s.dmp", path.c_str());
		fclose(f);
	}
	f = nowide::fopen((path + ".log").c_str(), "wt");
	if (f != nullptr)
	{
		InMemoryListener *listener = InMemoryListener::getInstance();
		if (listener != nullptr)
			for (const std::string& line : listener->getLog())
				fputs(line.c_str(), f);
		fprintf(f, "Version: %s\nGame: %s\n", GIT_VERSION, settings.content.gameId.c_str());
		fclose(f);
	}
}
#else
static void writeCrashDump(EXCEPTION_POINTERS *ep) {
}
#endif

static LONG WINAPI exceptionHandler(EXCEPTION_POINTERS *ep)
{
	u32 dwCode = ep->ExceptionRecord->ExceptionCode;

	if (dwCode < 0x80000000u || (dwCode & APPLICATION_ERROR_MASK) != 0)
		// software exceptions, debug messages
		return EXCEPTION_CONTINUE_SEARCH;

	if (dwCode != EXCEPTION_ACCESS_VIOLATION)
	{
		// Call the previous unhandled exception handler (presumably Breakpad) if any and terminate
	    if (prevExceptionHandler != nullptr)
	    {
	    	LONG action = prevExceptionHandler(ep);
	    	if (action != EXCEPTION_EXECUTE_HANDLER)
	    		return action;
	    }
		writeCrashDump(ep);
		RaiseFailFastException(ep->ExceptionRecord, ep->ContextRecord, 0);
    	return EXCEPTION_CONTINUE_SEARCH;
	}

	EXCEPTION_RECORD* pExceptionRecord = ep->ExceptionRecord;
	u8* address = (u8 *)pExceptionRecord->ExceptionInformation[1];

	// Ram watcher for net rollback
	if (memwatch::writeAccess(address))
		return EXCEPTION_CONTINUE_EXECUTION;
	// code protection in RAM
	if (bm_RamWriteAccess(address))
		return EXCEPTION_CONTINUE_EXECUTION;
	// texture protection in VRAM
	if (VramLockedWrite(address))
		return EXCEPTION_CONTINUE_EXECUTION;
#if FEAT_SHREC == DYNAREC_JIT
	// FPCB jump table protection
	if (addrspace::bm_lockedWrite(address))
		return EXCEPTION_CONTINUE_EXECUTION;
#endif

	host_context_t context;
	readContext(ep, context);
#if FEAT_SHREC == DYNAREC_JIT
	// fast mem access rewriting
	if (sh4Dynarec->rewrite(context, address))
	{
		writeContext(ep, context);
		return EXCEPTION_CONTINUE_EXECUTION;
	}
#endif

	ERROR_LOG(COMMON, "[GPF] Thread:%s PC %p unhandled access to %p", getThreadName(), (void *)context.pc, address);
	if (prevExceptionHandler != nullptr)
		prevExceptionHandler(ep);
	writeCrashDump(ep);

	RaiseFailFastException(ep->ExceptionRecord, ep->ContextRecord, 0);
	return EXCEPTION_CONTINUE_SEARCH;
}

#if defined(_WIN64) && !defined(LIBRETRO) && !defined(TARGET_UWP) && !defined(USE_BREAKPAD)
// Last chance for the other exceptions, which the vectored handler leaves to the program's handlers
static LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS *ep)
{
	ERROR_LOG(COMMON, "[EXCEPTION] Thread:%s PC %p code %08x", getThreadName(), ep->ExceptionRecord->ExceptionAddress,
			(unsigned)ep->ExceptionRecord->ExceptionCode);
	writeCrashDump(ep);
	return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void os_InstallFaultHandler()
{
#if !defined(LIBRETRO) && !defined(TARGET_UWP) && !defined(USE_BREAKPAD)
	// Loaded beforehand: loading a library while crashing could deadlock
	if (miniDumpWriteDump == nullptr)
		miniDumpWriteDump = dbghelpLib.getFunc("MiniDumpWriteDump", miniDumpWriteDump);
#endif
#if defined(_WIN64) && !defined(TARGET_UWP)
	prevExceptionHandler = SetUnhandledExceptionFilter(nullptr);
#if !defined(LIBRETRO) && !defined(USE_BREAKPAD)
	SetUnhandledExceptionFilter(unhandledExceptionFilter);
#endif
	vectoredHandler = AddVectoredExceptionHandler(1, exceptionHandler);
#else
	prevExceptionHandler = SetUnhandledExceptionFilter(exceptionHandler);
	(void)vectoredHandler;
#endif
}

void os_UninstallFaultHandler()
{
#if defined(_WIN64) && !defined(TARGET_UWP)
	RemoveVectoredExceptionHandler(vectoredHandler);
#endif
	SetUnhandledExceptionFilter(prevExceptionHandler);
}
