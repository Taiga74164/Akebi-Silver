#include "pch.h"

#include "core/crash.h"

#include "core/log.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace core::crash
{
    namespace
    {

        constexpr DWORD statusHeapCorruption = 0xC0000374;
        // EH_EXCEPTION_NUMBER and EH_MAGIC_NUMBER1 in the CRT's ehdata.h.
        constexpr DWORD cppException = 0xE06D7363;
        constexpr ULONG_PTR cppMagicNumber = 0x19930520;
        constexpr int maxReports = 16;
        constexpr std::size_t stackScanSlots = 128;
        constexpr std::size_t maxStackFrames = 24;
        constexpr DWORD executableProtection =
            PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

        PVOID g_handler = nullptr;
        std::array<std::atomic<std::uintptr_t>, maxReports> g_reported{};

        // Each faulting address is reported once; the game raises some exceptions periodically.
        bool firstReport(std::uintptr_t address)
        {
            for (auto& slot : g_reported)
            {
                std::uintptr_t expected = 0;
                if (slot.compare_exchange_strong(expected, address)) return true;
                if (expected == address) return false;
            }
            return false;
        }

        bool isFatal(DWORD code)
        {
            switch (code)
            {
            case EXCEPTION_ACCESS_VIOLATION:
            case EXCEPTION_ILLEGAL_INSTRUCTION:
            case EXCEPTION_PRIV_INSTRUCTION:
            case EXCEPTION_STACK_OVERFLOW:
            case EXCEPTION_INT_DIVIDE_BY_ZERO:
            case EXCEPTION_IN_PAGE_ERROR:
            case statusHeapCorruption:
                return true;
            default:
                return false;
            }
        }

        bool isExecutable(std::uintptr_t address)
        {
            MEMORY_BASIC_INFORMATION info{};
            return VirtualQuery(reinterpret_cast<LPCVOID>(address), &info, sizeof(info)) &&
                   info.State == MEM_COMMIT && (info.Protect & executableProtection) != 0;
        }

        bool isOurImage(const void* address)
        {
            MEMORY_BASIC_INFORMATION info{};
            return VirtualQuery(address, &info, sizeof(info)) &&
                   info.AllocationBase == &__ImageBase;
        }

        // Without a function table no __except or catch in this image is ever found. The loader
        // registers it for a normally loaded DLL; manual mappers may not.
        void registerFunctionTable()
        {
            DWORD64 base = 0;
            if (RtlLookupFunctionEntry(
                    reinterpret_cast<DWORD64>(&registerFunctionTable), &base, nullptr))
                return;

            const auto* image = reinterpret_cast<const std::uint8_t*>(&__ImageBase);
            const auto* headers =
                reinterpret_cast<const IMAGE_NT_HEADERS*>(image + __ImageBase.e_lfanew);
            if (__ImageBase.e_magic != IMAGE_DOS_SIGNATURE ||
                headers->Signature != IMAGE_NT_SIGNATURE)
            {
                LOG_WARNING("Image headers were erased; exceptions cannot be handled");
                return;
            }
            const IMAGE_DATA_DIRECTORY& directory =
                headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
            if (!RtlAddFunctionTable(
                    reinterpret_cast<PRUNTIME_FUNCTION>(reinterpret_cast<std::uintptr_t>(image) +
                                                        directory.VirtualAddress),
                    directory.Size / sizeof(RUNTIME_FUNCTION),
                    reinterpret_cast<DWORD64>(image)))
                LOG_WARNING("Function table was not registered; exceptions cannot be handled");
        }

        // _CxxThrowException asks the loader for the image base of the throw info. Without one it
        // marks the exception as pure MSIL, which native catch blocks ignore.
        void restoreThrowImage(EXCEPTION_RECORD& record)
        {
            if (record.ExceptionCode != cppException || record.NumberParameters < 4 ||
                record.ExceptionInformation[3] != 0 ||
                !isOurImage(reinterpret_cast<const void*>(record.ExceptionInformation[2])))
                return;
            record.ExceptionInformation[0] = cppMagicNumber;
            record.ExceptionInformation[3] = reinterpret_cast<ULONG_PTR>(&__ImageBase);
        }

        // Manually mapped images are not in the loader list, so fall back to the allocation base.
        std::string describe(std::uintptr_t address)
        {
            HMODULE module = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(address),
                                   &module))
            {
                std::array<wchar_t, MAX_PATH> path{};
                GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
                return std::format("{}+0x{:X}",
                                   std::filesystem::path(path.data()).filename().string(),
                                   address - reinterpret_cast<std::uintptr_t>(module));
            }

            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(address), &info, sizeof(info)))
                return std::format("0x{:X}", address);
            const auto base = reinterpret_cast<std::uintptr_t>(info.AllocationBase);
            if (info.AllocationBase == &__ImageBase)
                return std::format("akebi-silver+0x{:X}", address - base);
            return std::format("0x{:X} (allocation 0x{:X}+0x{:X})", address, base, address - base);
        }

        std::size_t readStack(std::uintptr_t rsp, std::span<std::uintptr_t> out)
        {
            std::size_t count = 0;
            __try
            {
                const auto* slots = reinterpret_cast<const std::uintptr_t*>(rsp);
                for (; count < out.size(); ++count)
                    out[count] = slots[count];
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
            return count;
        }

        // Raw stack scan, not an unwind; it lists stale return addresses too.
        void logStack(std::uintptr_t rsp)
        {
            std::array<std::uintptr_t, stackScanSlots> slots{};
            const std::size_t count = readStack(rsp, slots);
            std::size_t frames = 0;
            for (std::size_t i = 0; i < count && frames < maxStackFrames; ++i)
            {
                if (!isExecutable(slots[i])) continue;
                LOG_ERROR("  [rsp+0x{:03X}] {}", i * sizeof(std::uintptr_t), describe(slots[i]));
                ++frames;
            }
        }

        // Formats and logs inside the handler; a crash inside the logger itself can
        // deadlock on its mutex.
        LONG CALLBACK onException(EXCEPTION_POINTERS* info)
        {
            restoreThrowImage(*info->ExceptionRecord);
            const EXCEPTION_RECORD& record = *info->ExceptionRecord;
            if (!isFatal(record.ExceptionCode) ||
                !firstReport(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress)))
                return EXCEPTION_CONTINUE_SEARCH;

            const CONTEXT& context = *info->ContextRecord;
            LOG_ERROR("Exception 0x{:08X} (first chance) at {} on thread {}",
                      record.ExceptionCode,
                      describe(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress)),
                      GetCurrentThreadId());
            if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2)
            {
                constexpr std::array<std::string_view, 9> operations{
                    "read", "write", "", "", "", "", "", "", "execute"};
                const auto operation = record.ExceptionInformation[0];
                LOG_ERROR("  {} of 0x{:X}",
                          operation < operations.size() ? operations[operation] : "access",
                          record.ExceptionInformation[1]);
            }
            LOG_ERROR("  rax={:016X} rbx={:016X} rcx={:016X} rdx={:016X}",
                      context.Rax,
                      context.Rbx,
                      context.Rcx,
                      context.Rdx);
            LOG_ERROR("  rsi={:016X} rdi={:016X} r8={:016X}  r9={:016X}",
                      context.Rsi,
                      context.Rdi,
                      context.R8,
                      context.R9);
            LOG_ERROR("  rsp={:016X} rbp={:016X}", context.Rsp, context.Rbp);
            logStack(context.Rsp);
            return EXCEPTION_CONTINUE_SEARCH;
        }

    } // namespace

    void install()
    {
        registerFunctionTable();
        if (!g_handler) g_handler = AddVectoredExceptionHandler(1, &onException);
    }

    void uninstall()
    {
        if (g_handler) RemoveVectoredExceptionHandler(std::exchange(g_handler, nullptr));
    }

} // namespace core::crash
