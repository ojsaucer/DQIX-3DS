// nds_oracle — the separate melonDS-backed differential oracle (M2-113).
//
// This is a GPL-3.0 program that links the pinned melonDS 1.1 core. It is
// never linked into our native runtime and is never a build dependency of
// it (ADR-013): it exists only to produce reference behaviour for the
// differential.
//
// It speaks a small line protocol on stdin/stdout; the Python server
// (tools/m2/oracle_server.py, --backend melonds) owns the loopback JSON
// endpoint and translates. Commands:
//
//     reset                      -> ok
//     run vblank9 N              -> reached 1 | reached 0 terminal 1
//     counts                     -> event counters as k=v pairs (incl. insns9/7)
//     insns                      -> insns9=<n> insns7=<n> reset=1, then zeroes them
//     advance N                  -> ok frames=N insns9=<delta> insns7=<delta> running=0|1
//     savestate PATH             -> ok bytes=<n> | error <reason>
//     loadstate PATH             -> ok | error <reason>
//     mem mainram ADDR LEN       -> hex <hex>
//     fb a|b                     -> hex <hex>
//     touch X Y 0|1              -> ok | error <reason>
//     keys MASK                  -> ok
//     quit                       -> (exit)
//
// Events it reports (all nine):
//   vblank9, vblank7   GPU VBlank, once per frame per CPU
//   irq9, irq7         every IRQ request raised per CPU
//   ipcsync_w          writes to 0x04000180 from either CPU
//   fifo9to7, fifo7to9  words actually accepted into the FIFO
//   spi_w              writes to the SPI control or data register
//   soundbias_w        writes to SOUNDBIAS (0x04000504)
// The definitions are the ones a native runtime has to match: a FIFO
// write that is refused (disabled or full) is not a transfer, and a
// 32-bit SPI write touches two registers and counts twice.
//
// No BIOS/ROM bytes are printed, uploaded or written to a tracked file:
// the ROM and BIOS paths are the owner's, passed on the command line.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "NDS.h"
#include "NDSCart.h"
#include "oracle_counters.h"

namespace OracleCounters
{
std::atomic<unsigned long long> irq[2][32];
std::atomic<unsigned long long> vblank[2];
std::atomic<unsigned long long> ipcsync_w;
std::atomic<unsigned long long> fifo9to7;
std::atomic<unsigned long long> fifo7to9;
std::atomic<unsigned long long> spi_w;
std::atomic<unsigned long long> soundbias_w;
// Executed instructions per CPU (ARM.cpp, interpreter only).
std::atomic<unsigned long long> insns[2];
}

using namespace melonDS;

// ---------------------------------------------------------------------------
// Platform hooks (melonDS frontend interface). Minimal on purpose: no audio
// device, no netplay, no camera, no dynamic libraries.
// ---------------------------------------------------------------------------

namespace melonDS::Platform
{

struct FileHandle { FILE* file; };

static std::mutex g_logLock;

std::string GetLocalFilePath(const std::string& filename) { return filename; }

FileHandle* OpenFile(const std::string& path, FileMode mode)
{
    const char* spec = "rb";
    if (mode & FileMode::Write)
        spec = (mode & FileMode::Read) ? "r+b" : "wb";
    FILE* file = std::fopen(path.c_str(), spec);
    if (!file)
        return nullptr;
    return new FileHandle {file};
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode)
{
    return OpenFile(path, mode);
}

bool FileExists(const std::string& name)
{
    if (FILE* file = std::fopen(name.c_str(), "rb"))
    {
        std::fclose(file);
        return true;
    }
    return false;
}

bool LocalFileExists(const std::string& name) { return FileExists(name); }

bool CheckFileWritable(const std::string& filepath)
{
    if (FILE* file = std::fopen(filepath.c_str(), "ab"))
    {
        std::fclose(file);
        return true;
    }
    return false;
}

bool CheckLocalFileWritable(const std::string& filepath)
{
    return CheckFileWritable(filepath);
}

bool CloseFile(FileHandle* file)
{
    if (!file) return false;
    std::fclose(file->file);
    delete file;
    return true;
}

bool IsEndOfFile(FileHandle* file) { return std::feof(file->file) != 0; }

bool FileReadLine(char* str, int count, FileHandle* file)
{
    return std::fgets(str, count, file->file) != nullptr;
}

u64 FilePosition(FileHandle* file)
{
    return static_cast<u64>(std::ftell(file->file));
}

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin)
{
    int whence = SEEK_SET;
    if (origin == FileSeekOrigin::Current) whence = SEEK_CUR;
    if (origin == FileSeekOrigin::End) whence = SEEK_END;
    return std::fseek(file->file, static_cast<long>(offset), whence) == 0;
}

void FileRewind(FileHandle* file) { std::rewind(file->file); }

u64 FileRead(void* data, u64 size, u64 count, FileHandle* file)
{
    return std::fread(data, static_cast<size_t>(size),
                      static_cast<size_t>(count), file->file);
}

bool FileFlush(FileHandle* file) { return std::fflush(file->file) == 0; }

u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file)
{
    return std::fwrite(data, static_cast<size_t>(size),
                       static_cast<size_t>(count), file->file);
}

u64 FileWriteFormatted(FileHandle* file, const char* fmt, ...)
{
    std::va_list args;
    va_start(args, fmt);
    int written = std::vfprintf(file->file, fmt, args);
    va_end(args);
    return written < 0 ? 0 : static_cast<u64>(written);
}

u64 FileLength(FileHandle* file)
{
    long pos = std::ftell(file->file);
    std::fseek(file->file, 0, SEEK_END);
    long end = std::ftell(file->file);
    std::fseek(file->file, pos, SEEK_SET);
    return end < 0 ? 0 : static_cast<u64>(end);
}

void Log(LogLevel level, const char* fmt, ...)
{
    const char* tag = "info";
    if (level == LogLevel::Debug) tag = "debug";
    if (level == LogLevel::Warn) tag = "warn";
    if (level == LogLevel::Error) tag = "error";
    std::lock_guard<std::mutex> guard(g_logLock);
    std::fprintf(stderr, "[melonDS %s] ", tag);
    std::va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
    std::fputc('\n', stderr);
}

struct Thread { std::thread thread; };
Thread* Thread_Create(std::function<void()> func)
{
    return new Thread { std::thread(func) };
}
void Thread_Free(Thread* thread) { delete thread; }
void Thread_Wait(Thread* thread)
{
    if (thread && thread->thread.joinable())
        thread->thread.join();
}

struct Semaphore
{
    std::mutex mutex;
    std::condition_variable cv;
    int count = 0;
};
Semaphore* Semaphore_Create() { return new Semaphore(); }
void Semaphore_Free(Semaphore* sema) { delete sema; }
void Semaphore_Reset(Semaphore* sema)
{
    std::lock_guard<std::mutex> guard(sema->mutex);
    sema->count = 0;
}
void Semaphore_Wait(Semaphore* sema)
{
    std::unique_lock<std::mutex> lock(sema->mutex);
    sema->cv.wait(lock, [&] { return sema->count > 0; });
    sema->count--;
}
bool Semaphore_TryWait(Semaphore* sema, int timeout_ms)
{
    std::unique_lock<std::mutex> lock(sema->mutex);
    if (sema->count > 0) { sema->count--; return true; }
    if (timeout_ms <= 0) return false;
    return sema->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                             [&] { return sema->count > 0; })
           ? (sema->count--, true) : false;
}
void Semaphore_Post(Semaphore* sema, int count)
{
    std::lock_guard<std::mutex> guard(sema->mutex);
    sema->count += count;
    sema->cv.notify_all();
}

struct Mutex { std::mutex mutex; };
Mutex* Mutex_Create() { return new Mutex(); }
void Mutex_Free(Mutex* mutex) { delete mutex; }
void Mutex_Lock(Mutex* mutex) { mutex->mutex.lock(); }
void Mutex_Unlock(Mutex* mutex) { mutex->mutex.unlock(); }
bool Mutex_TryLock(Mutex* mutex) { return mutex->mutex.try_lock(); }

void Sleep(u64 usecs)
{
    std::this_thread::sleep_for(std::chrono::microseconds(usecs));
}

u64 GetMSCount()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

u64 GetUSCount()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

void SignalStop(StopReason reason, void* userdata)
{
    std::fprintf(stderr, "[nds_oracle] stop reason %d\n", static_cast<int>(reason));
}

void WriteNDSSave(const u8*, u32, u32, u32, void*) {}
void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}

int MP_SendPacket(u8*, int, u64, void*) { return 0; }
int MP_RecvPacket(u8*, u64*, void*) { return 0; }
int MP_SendCmd(u8*, int, u64, void*) { return 0; }
int MP_SendReply(u8*, int, u64, u16, void*) { return 0; }
int MP_SendAck(u8*, int, u64, void*) { return 0; }
int MP_RecvHostPacket(u8*, u64*, void*) { return 0; }
u16 MP_RecvReplies(u8*, u64, u16, void*) { return 0; }
void MP_Begin(void*) {}
void MP_End(void*) {}

int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}

void Mic_Start(void*) {}
void Mic_Stop(void*) {}
int Mic_ReadInput(s16*, int, void*) { return 0; }

struct AACDecoder {};
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0.0f; }

struct DynamicLibrary {};
DynamicLibrary* DynamicLibrary_Load(const char*) { return nullptr; }
void DynamicLibrary_Unload(DynamicLibrary*) {}
void* DynamicLibrary_LoadFunction(DynamicLibrary*, const char*) { return nullptr; }

} // namespace melonDS::Platform

// ---------------------------------------------------------------------------
// Frontend
// ---------------------------------------------------------------------------

static std::unique_ptr<NDS> g_nds;
static const u32 MAINRAM_SIZE = 4 * 1024 * 1024;

static u64 ReadCounter(std::atomic<unsigned long long>& counter)
{
    return counter.load();
}

static u64 IrqTotal(int cpu)
{
    u64 total = 0;
    for (int irq = 0; irq < 32; irq++)
        total += ReadCounter(OracleCounters::irq[cpu][irq]);
    return total;
}

static bool LoadFile(const char* path, std::vector<u8>& out)
{
    FILE* file = std::fopen(path, "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size <= 0) { std::fclose(file); return false; }
    out.resize(static_cast<size_t>(size));
    size_t got = std::fread(out.data(), 1, out.size(), file);
    std::fclose(file);
    return got == out.size();
}

static void PrintHex(const u8* data, size_t length)
{
    static const char* digits = "0123456789abcdef";
    std::fputs("hex ", stdout);
    for (size_t i = 0; i < length; i++)
    {
        std::fputc(digits[data[i] >> 4], stdout);
        std::fputc(digits[data[i] & 0xF], stdout);
    }
    std::fputc('\n', stdout);
}

int main(int argc, char** argv)
{
    const char* romPath = nullptr;
    const char* bios7Path = nullptr;
    for (int i = 1; i < argc; i++)
    {
        if (!std::strcmp(argv[i], "--rom") && i + 1 < argc) romPath = argv[++i];
        else if (!std::strcmp(argv[i], "--bios7") && i + 1 < argc) bios7Path = argv[++i];
        else
        {
            std::fprintf(stderr, "usage: nds_oracle --rom FILE [--bios7 FILE]\n");
            return 2;
        }
    }
    if (!romPath)
    {
        std::fprintf(stderr, "refused: rom-missing\n");
        return 2;
    }

    std::vector<u8> rom;
    if (!LoadFile(romPath, rom) || rom.size() < 0x200)
    {
        std::fprintf(stderr, "refused: rom-unreadable (%s)\n", romPath);
        return 2;
    }

    std::fprintf(stderr, "[nds_oracle] loading bios/firmware\n");
    NDSArgs args;
    // melonDS 1.1 defaults NDSArgs::JIT to JITArgs(), i.e. the JIT is
    // compiled in *and* enabled unless a caller clears it. An exact executed-
    // instruction count only exists at the interpreter's execute point
    // (src/ARM.cpp), so the counting build asks for the interpreter
    // explicitly. This used to be read the other way round from "the
    // frontend never sets NDSArgs::JIT", which was wrong.
    args.JIT = std::nullopt;
    // DQ_ORACLE_GDB7=<port> arms the ARM7 GDB stub and makes it wait for a
    // client before the first instruction, so a breakpoint can be set before
    // the program reaches the address under study. Development only.
    if (const char* gdbPort = std::getenv("DQ_ORACLE_GDB7"))
    {
        args.GDB = GDBArgs{static_cast<u16>(std::atoi(gdbPort)), 0, true, false};
        std::fprintf(stderr, "[nds_oracle] ARM7 GDB stub on port %s, waiting\n", gdbPort);
    }
    if (bios7Path)
    {
        std::vector<u8> bios7;
        if (!LoadFile(bios7Path, bios7) || bios7.size() != 0x4000)
        {
            std::fprintf(stderr, "refused: bios7-unreadable (%s)\n", bios7Path);
            return 2;
        }
        args.ARM7BIOS = std::make_unique<ARM7BIOSImage>();
        std::memcpy(args.ARM7BIOS->data(), bios7.data(), 0x4000);
    }

    std::fprintf(stderr, "[nds_oracle] parsing rom (%zu B)\n", rom.size());
    auto cart = NDSCart::ParseROM(rom.data(), static_cast<u32>(rom.size()));
    if (!cart)
    {
        std::fprintf(stderr, "refused: rom-parse-failed\n");
        return 2;
    }

    std::fprintf(stderr, "[nds_oracle] allocating core\n");
    g_nds = std::make_unique<NDS>(std::move(args), nullptr);
    std::fprintf(stderr, "[nds_oracle] core allocated\n");
    g_nds->SetNDSCart(std::move(cart));
    g_nds->Reset();
    g_nds->SetupDirectBoot(romPath);
    // Start() sets Running; without it RunFrame() does nothing at all.
    g_nds->Start();

    // A JIT build never returns to the interpreter's execute point, so its
    // instruction count would silently read zero. Refuse instead (this is the
    // trap the throughput record documents).
    if (g_nds->IsJITEnabled())
    {
        std::fputs("refused: jit-enabled-undercounts\n", stdout);
        std::fprintf(stderr, "[nds_oracle] JIT is enabled; instruction counting "
                             "would undercount\n");
        return 2;
    }

    std::fprintf(stderr, "[nds_oracle] booted %s\n", romPath);

    char line[4096];
    while (std::fgets(line, sizeof(line), stdin))
    {
        char command[64] = {0};
        if (std::sscanf(line, "%63s", command) != 1)
            continue;

        if (!std::strcmp(command, "quit"))
            break;

        if (!std::strcmp(command, "reset"))
        {
            g_nds->Reset();
            g_nds->SetupDirectBoot(romPath);
            g_nds->Start();
            std::fputs("ok\n", stdout);
        }
        else if (!std::strcmp(command, "counts"))
        {
            std::printf("vblank9=%llu vblank7=%llu ipcsync_w=%llu "
                        "fifo9to7=%llu fifo7to9=%llu spi_w=%llu "
                        "irq9=%llu irq7=%llu soundbias_w=%llu "
                        "insns9=%llu insns7=%llu\n",
                        ReadCounter(OracleCounters::vblank[0]),
                        ReadCounter(OracleCounters::vblank[1]),
                        ReadCounter(OracleCounters::ipcsync_w),
                        ReadCounter(OracleCounters::fifo9to7),
                        ReadCounter(OracleCounters::fifo7to9),
                        ReadCounter(OracleCounters::spi_w),
                        IrqTotal(0), IrqTotal(1),
                        ReadCounter(OracleCounters::soundbias_w),
                        ReadCounter(OracleCounters::insns[0]),
                        ReadCounter(OracleCounters::insns[1]));
        }
        else if (!std::strcmp(command, "insns"))
        {
            // Read and zero in one reply, so "insns" itself is the window
            // boundary: the caller never has to subtract two readings.
            const u64 insns9 = OracleCounters::insns[0].exchange(0);
            const u64 insns7 = OracleCounters::insns[1].exchange(0);
            std::printf("insns9=%llu insns7=%llu reset=1\n", insns9, insns7);
        }
        else if (!std::strcmp(command, "savestate") ||
                 !std::strcmp(command, "loadstate"))
        {
            char path[1024] = {0};
            const bool save = !std::strcmp(command, "savestate");
            if (std::sscanf(line, "%*s %1023s", path) != 1)
            {
                std::printf("error bad-%s\n", command);
                continue;
            }
            if (save)
            {
                melonDS::Savestate state;
                if (!g_nds->DoSavestate(&state))
                {
                    std::fputs("error savestate-failed\n", stdout);
                    continue;
                }
                state.Finish();
                std::FILE* file = std::fopen(path, "wb");
                if (!file || state.Error)
                {
                    if (file) std::fclose(file);
                    std::fputs("error savestate-write-failed\n", stdout);
                    continue;
                }
                const u32 length = state.Length();
                const bool wrote =
                    std::fwrite(state.Buffer(), 1, length, file) == length;
                std::fclose(file);
                if (wrote)
                    std::printf("ok bytes=%u\n", length);
                else
                    std::fputs("error short-write\n", stdout);
            }
            else
            {
                std::vector<u8> data;
                if (!LoadFile(path, data) || data.size() < 0x10)
                {
                    std::fputs("error loadstate-unreadable\n", stdout);
                    continue;
                }
                melonDS::Savestate state(data.data(),
                                         static_cast<u32>(data.size()), false);
                if (!g_nds->DoSavestate(&state))
                {
                    std::fputs("error loadstate-failed\n", stdout);
                    continue;
                }
                state.Finish();
                std::fputs("ok\n", stdout);
            }
        }
        else if (!std::strcmp(command, "advance"))
        {
            // Exactly N more frames, reported as an instruction delta. `run`
            // targets a cumulative event counter, which a savestate restores,
            // so it cannot express a window after loadstate.
            unsigned long long frames = 0;
            if (std::sscanf(line, "%*s %llu", &frames) != 1)
            {
                std::fputs("error bad-advance\n", stdout);
                continue;
            }
            const u64 before9 = ReadCounter(OracleCounters::insns[0]);
            const u64 before7 = ReadCounter(OracleCounters::insns[1]);
            for (unsigned long long frame = 0; frame < frames; frame++)
                g_nds->RunFrame();
            std::printf("ok frames=%llu insns9=%llu insns7=%llu running=%d\n",
                        frames,
                        ReadCounter(OracleCounters::insns[0]) - before9,
                        ReadCounter(OracleCounters::insns[1]) - before7,
                        g_nds->IsRunning() ? 1 : 0);
        }
        else if (!std::strcmp(command, "run"))
        {
            char event[32] = {0};
            unsigned long long target = 0;
            if (std::sscanf(line, "%*s %31s %llu", event, &target) != 2)
            {
                std::fputs("error bad-run\n", stdout);
                continue;
            }
            int cpu = -1;
            if (!std::strcmp(event, "vblank9")) cpu = 0;
            else if (!std::strcmp(event, "vblank7")) cpu = 1;
            else
            {
                std::printf("error unsupported-event %s\n", event);
                continue;
            }
            u64 frameBudget = target * 4 + 600;
            bool reached = false;
            for (u64 frame = 0; frame < frameBudget; frame++)
            {
                g_nds->RunFrame();
                if (ReadCounter(OracleCounters::vblank[cpu]) >= target)
                {
                    reached = true;
                    break;
                }
            }
            std::printf("reached %d terminal %d\n", reached ? 1 : 0,
                        g_nds->IsRunning() ? 0 : 1);
        }
        else if (!std::strcmp(command, "mem"))
        {
            char region[32] = {0};
            char addrText[32] = {0};
            char lengthText[32] = {0};
            if (std::sscanf(line, "%*s %31s %31s %31s", region, addrText,
                            lengthText) != 3)
            {
                std::fputs("error bad-mem\n", stdout);
                continue;
            }
            const long addr = static_cast<long>(std::strtoul(addrText, nullptr, 0));
            const long length = static_cast<long>(std::strtoul(lengthText, nullptr, 0));
            if (length <= 0 || length > static_cast<long>(MAINRAM_SIZE))
            {
                std::fputs("error bad-mem\n", stdout);
                continue;
            }
            if (std::strcmp(region, "mainram"))
            {
                std::printf("error unsupported-region %s\n", region);
                continue;
            }
            long offset = addr >= 0x02000000L ? addr - 0x02000000L : addr;
            if (offset < 0 || offset + length > MAINRAM_SIZE)
            {
                std::fputs("error read-outside-mainram\n", stdout);
                continue;
            }
            PrintHex(g_nds->MainRAM + offset, static_cast<size_t>(length));
        }
        else if (!std::strcmp(command, "fb"))
        {
            char engine[8] = {0};
            if (std::sscanf(line, "%*s %7s", engine) != 1
                || (engine[0] != 'a' && engine[0] != 'b'))
            {
                std::fputs("error bad-fb\n", stdout);
                continue;
            }
            const u32* fbs = g_nds->GPU.Framebuffer[g_nds->GPU.FrontBuffer]
                                              [engine[0] == 'a' ? 0 : 1].get();
            if (!fbs)
            {
                std::fputs("error framebuffer-missing\n", stdout);
                continue;
            }
            // melonDS stores the frame as little-endian BGRA u32 (B, G, R
            // in memory order). The protocol and our native runtime both
            // speak RGB565 little-endian, 2 bytes per pixel: convert here
            // so the comparison is on the same bytes.
            static u8 rgb565[256 * 192 * 2];
            for (int i = 0; i < 256 * 192; i++)
            {
                const u32 px = fbs[i];
                const u32 r = (px >> 16) & 0xFF;
                const u32 g = (px >> 8) & 0xFF;
                const u32 b = px & 0xFF;
                const u16 out = static_cast<u16>(((r >> 3) << 11)
                                                | ((g >> 2) << 5) | (b >> 3));
                rgb565[i * 2] = static_cast<u8>(out & 0xFF);
                rgb565[i * 2 + 1] = static_cast<u8>(out >> 8);
            }
            PrintHex(rgb565, sizeof(rgb565));
        }
        else if (!std::strcmp(command, "touch"))
        {
            unsigned x = 0, y = 0, down = 0;
            if (std::sscanf(line, "%*s %u %u %u", &x, &y, &down) != 3
                || x > 255 || y > 191)
            {
                std::fputs("error bad-touch\n", stdout);
                continue;
            }
            if (down) g_nds->TouchScreen(static_cast<u16>(x), static_cast<u16>(y));
            else g_nds->ReleaseScreen();
            std::fputs("ok\n", stdout);
        }
        else if (!std::strcmp(command, "keys"))
        {
            unsigned mask = 0;
            if (std::sscanf(line, "%*s %x", &mask) != 1)
            {
                std::fputs("error bad-keys\n", stdout);
                continue;
            }
            g_nds->SetKeyMask(mask);
            std::fputs("ok\n", stdout);
        }
        else if (!std::strcmp(command, "arm7"))
        {
            // ARM7 view of the state the native port cannot explain yet:
            // the registers, WRAMCNT, and the words at the addresses involved.
            std::printf("arm7 pc=%08X lr=%08X cpsr=%08X wramcnt=%u\n",
                        g_nds->ARM7.R[15], g_nds->ARM7.R[14], g_nds->ARM7.CPSR,
                        static_cast<unsigned>(g_nds->ARM7Read32(0x04000244u) >> 24) & 3u);
            for (u32 addr : {0x037F8000u, 0x037F80C0u, 0x03808000u, 0x03FFFFFCu, 0x0380918Cu})
            {
                std::printf("  [%08X] %08X %08X\n", addr,
                            g_nds->ARM7Read32(addr), g_nds->ARM7Read32(addr + 4u));
            }
        }
        else
        {
            std::printf("error unknown-command %s\n", command);
        }
        std::fflush(stdout);
    }

    g_nds.reset();
    return 0;
}
