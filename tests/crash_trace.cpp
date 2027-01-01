// Built into the test programs on Windows. If one crashes, this prints where, because a build log is often all there is.
#include <windows.h>
#include <dbghelp.h>

#include <cstdio>

namespace {

LONG WINAPI printCrash(EXCEPTION_POINTERS* info) {
    std::fflush(stdout);
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(process, nullptr, TRUE);
    std::fprintf(stderr, "CRASH 0x%08lX at %p", info->ExceptionRecord->ExceptionCode, info->ExceptionRecord->ExceptionAddress);
    if (info->ExceptionRecord->NumberParameters >= 2)
        std::fprintf(stderr, ", %s %p", info->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
                     reinterpret_cast<void*>(info->ExceptionRecord->ExceptionInformation[1]));
    std::fputc('\n', stderr);

    CONTEXT context = *info->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 24; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !frame.AddrPC.Offset) break;
        alignas(SYMBOL_INFO) char memory[sizeof(SYMBOL_INFO) + 512] = {};
        auto* symbol = reinterpret_cast<SYMBOL_INFO*>(memory);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 512;
        DWORD64 offset = 0;
        DWORD column = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        const bool named = SymFromAddr(process, frame.AddrPC.Offset, &offset, symbol) != FALSE;
        const bool placed = SymGetLineFromAddr64(process, frame.AddrPC.Offset, &column, &line) != FALSE;
        std::fprintf(stderr, "  %.300s  %s:%lu\n", named ? symbol->Name : "?", placed ? line.FileName : "?", placed ? line.LineNumber : 0ul);
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

[[maybe_unused]] const auto installed = SetUnhandledExceptionFilter(printCrash);

} // namespace
