#include "network/CrashReporter.h"

#include <cstdio>
#include <cstring>
#include <dbghelp.h>
#include <filesystem>
#include <system_error>

CrashReporter* CrashReporter::singleton;

LONG CrashReporter::ProcessException(_EXCEPTION_POINTERS* ExceptionInfo)
{
	_MINIDUMP_EXCEPTION_INFORMATION eInfo;
	char dumpFilepath[MAX_PATH];
	char appDescriptor[MAX_PATH];
	char dumpFilename[MAX_PATH];

	if (!(controls.actionToTake & AOC_SILENT_MODE)) {
		sprintf(appDescriptor, "%s has crashed.\nGenerate a report?", controls.appName);
		if (MessageBox(nullptr, appDescriptor, "Crash Reporter", MB_YESNO) == IDNO) {
			return EXCEPTION_CONTINUE_SEARCH;
		}
	}

	sprintf(appDescriptor, "%s %s", controls.appName, controls.appVersion);

	if (controls.actionToTake & AOC_WRITE_TO_DISK) {
		strcpy(dumpFilepath, controls.pathToMinidump);
		std::error_code error;
		std::filesystem::create_directories(dumpFilepath, error);
		size_t pathLength = strlen(dumpFilepath);
		if (pathLength != 0) {
			if (dumpFilepath[pathLength - 1] == '\\') {
				dumpFilepath[pathLength - 1] = '/';
			}
			else if (dumpFilepath[pathLength - 1] != '/') {
				strcat(dumpFilepath, "/");
			}
		}

		strcpy(dumpFilename, appDescriptor);
		unsigned int length = strlen(appDescriptor);
		for (unsigned int i = 0; i < length; i++) {
			if (dumpFilename[i] == ':') {
				dumpFilename[i] = '.';
			}
		}

		strcat(dumpFilepath, dumpFilename);
		strcat(dumpFilepath, ".dmp");

		HANDLE hFile = CreateFile(
			dumpFilepath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr
		);
		if (hFile == INVALID_HANDLE_VALUE) {
			return EXCEPTION_CONTINUE_SEARCH;
		}

		eInfo.ThreadId = GetCurrentThreadId();
		eInfo.ExceptionPointers = ExceptionInfo;
		eInfo.ClientPointers = FALSE;

		LONG result = EXCEPTION_EXECUTE_HANDLER;
		if (!MiniDumpWriteDump(
				GetCurrentProcess(),
				GetCurrentProcessId(),
				hFile,
				(MINIDUMP_TYPE) controls.minidumpType,
				ExceptionInfo ? &eInfo : nullptr,
				nullptr,
				nullptr
			)) {
			result = EXCEPTION_CONTINUE_SEARCH;
		}

		CloseHandle(hFile);
		return result;
	}

	return EXCEPTION_EXECUTE_HANDLER;
}

LONG WINAPI CrashExceptionFilter(_EXCEPTION_POINTERS* ExceptionInfo)
{
	return CrashReporter::singleton->ProcessException(ExceptionInfo);
}

BOOL PreventSetUnhandledExceptionFilter()
{
	HMODULE hKernel32 = LoadLibrary("kernel32.dll");
	if (hKernel32 == nullptr) {
		return FALSE;
	}

	void* pOrgEntry = GetProcAddress(hKernel32, "SetUnhandledExceptionFilter");
	if (pOrgEntry == nullptr) {
		return FALSE;
	}

#ifdef _WIN64
	static const unsigned char returnNull[] = {0x33, 0xc0, 0xc3};
#else
	static const unsigned char returnNull[] = {0x33, 0xc0, 0xc2, 0x04, 0x00};
#endif

	SIZE_T bytesWritten;
	return WriteProcessMemory(GetCurrentProcess(), pOrgEntry, returnNull, sizeof(returnNull), &bytesWritten);
}

void CrashReporter::Start()
{
	SetUnhandledExceptionFilter(CrashExceptionFilter);

	PreventSetUnhandledExceptionFilter();
}
